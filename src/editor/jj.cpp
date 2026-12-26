// Jujutsu (jj.hpp): the templates blit asks jj with, and how its answers
// are read. Fields end with \x1f and records with \x1e or a newline, as
// the formats blit gives git do; a file's text comes last in its record.
#include "jj.hpp"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdlib>
#include <ctime>
#include <thread>
#include <unordered_map>
#include <utility>

#include "amount.hpp"
#include "strutil.hpp"
#include "threadstart.hpp"

namespace blit {

namespace {

// (Fields of a change every template that lists changes ends with.)
#define JJ_MARKS "if(current_working_copy, \"w\") ++ if(immutable, \"i\") ++ if(empty, \"e\") ++ if(conflict, \"c\") ++ if(divergent, \"d\")"
#define JJ_PARENTS "parents.map(|p| p.commit_id()).join(\" \")"

// The change in work, and the files in it: jj's letter for each, its path
// before and after, and the files with conflicts (some of them only
// inherited from the parent).
constexpr const char* kChangeTemplate =
    "change_id.shortest(8) ++ \"\\x1f\" ++ commit_id ++ \"\\x1f\" ++ " JJ_PARENTS " ++ \"\\x1f\" ++ " JJ_MARKS " ++ \"\\x1f\" ++ description ++ \"\\x1e\" ++ "
    "self.diff().files().map(|f| f.status_char() ++ \"\\x1f\" ++ f.source().path() ++ \"\\x1f\" ++ f.target().path()).join(\"\\x1e\") ++ \"\\x1d\" ++ "
    "if(conflict, self.conflicted_files().map(|f| f.path()).join(\"\\x1e\"))";

// History: a commit of the log a record. (A divergent change's id names
// several commits: the commit's own is shown for it.)
constexpr const char* kLogTemplate =
    "if(divergent, commit_id.shortest(8), change_id.shortest(8)) ++ \"\\x1f\" ++ author.name() ++ \"\\x1f\" ++ committer.timestamp().format(\"%s\") ++ \"\\x1f\" ++ "
    "description.first_line() ++ \"\\x1f\" ++ commit_id ++ \"\\x1f\" ++ " JJ_PARENTS " ++ \"\\x1f\" ++ "
    "separate(\", \", if(current_working_copy, \"HEAD -> @\"), local_bookmarks.map(|b| \"bookmark: \" ++ b.name()).join(\", \"), "
    "remote_bookmarks.filter(|b| b.remote() != \"git\" && !b.synced()).map(|b| \"remote: \" ++ b.name() ++ \"@\" ++ b.remote()).join(\", \"), "
    "tags.map(|t| \"tag: \" ++ t.name()).join(\", \")) ++ \"\\x1f\" ++ " JJ_MARKS " ++ \"\\x1e\"";

constexpr const char* kBookmarksTemplate =
    "name ++ \"\\x1f\" ++ remote ++ \"\\x1f\" ++ if(present, \"p\") ++ if(conflict, \"c\") ++ if(tracked, \"t\") ++ \"\\x1f\" ++ "
    "if(remote && tracked, tracking_ahead_count.lower() ++ \" \" ++ tracking_behind_count.lower()) ++ \"\\x1f\" ++ "
    "if(normal_target, normal_target.commit_id()) ++ \"\\n\"";

constexpr const char* kTagsTemplate = "if(!remote && present, name ++ \"\\n\")";

// (What it ran as: a restore of blit's own after an undo is known by it.
// jj 0.43 gave it another name.)
std::string ops_template(const JjVersion& v) {
    return std::string("id ++ \"\\x1f\" ++ parents.map(|p| p.id()).join(\" \") ++ \"\\x1f\" ++ if(snapshot, \"s\") ++ \"\\x1f\" ++ time.start().format(\"%s\") ++ \"\\x1f\" ++ ") +
           "description.first_line() ++ \"\\x1f\" ++ " + (v.major > 0 || v.minor >= 43 ? "attributes" : "tags") + " ++ \"\\x1e\"";
}

constexpr const char* kAnnotateTemplate =
    "commit.commit_id() ++ \"\\x1f\" ++ commit.author().name() ++ \"\\x1f\" ++ commit.author().timestamp().format(\"%s\") ++ \"\\x1f\" ++ "
    "commit.description().first_line() ++ \"\\x1f\" ++ commit.parents().map(|p| p.commit_id()).join(\" \") ++ \"\\x1f\" ++ original_line_number ++ \"\\x1f\" ++ content";

// blit's own mark on a restore that keeps edits after an undo: a setting jj
// does not know, which its record of operations has with the command's words.
constexpr const char* kKeepMark = "blit.keep=true";

constexpr const char* kUnseen = "--ignore-working-copy";  // (the files not taken into the change first)

// The text up to `sep`, taken off the front with it.
std::string_view take(std::string_view* s, char sep) {
    const size_t at = s->find(sep);
    const std::string_view head = s->substr(0, at);
    *s = at == std::string_view::npos ? std::string_view{} : s->substr(at + 1);
    return head;
}

bool zeros(std::string_view hash) { return hash.find_first_not_of('0') == std::string_view::npos; }

// Commits' ids between spaces, without the root's (which is no commit of anyone's).
std::vector<std::string> ids_of(std::string_view s) {
    std::vector<std::string> out;
    while (!s.empty())
        if (const std::string_view id = take(&s, ' '); !id.empty() && !zeros(id)) out.emplace_back(id);
    return out;
}

i64 number(std::string_view s) { return std::strtoll(std::string(s).c_str(), nullptr, 10); }

std::string without_end(std::string_view s) { return std::string(str_trim_right(s, " \r\n")); }

// What jj complained of, without the warnings before it.
std::string complaint(const JjRan& r) {
    for (const char* word : {"Error:", "error:"})
        if (const size_t at = r.err.find(word); at != std::string::npos && (at == 0 || r.err[at - 1] == '\n')) return without_end(std::string_view(r.err).substr(at));
    return without_end(r.err.empty() ? r.out : r.err);
}

std::string quoted(std::string_view s) {
    std::string out = "\"";
    for (const char c : s) {
        if (c == '"' || c == '\\') out += '\\';
        if (c == '\n') out += "\\n";
        else if (c == '\t') out += "\\t";
        else if (c == '\r') out += "\\r";
        else out += c;
    }
    return out + '"';
}

bool word_char(char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_' || static_cast<unsigned char>(c) >= 0x80; }

std::string with_crlf(std::string_view s) {
    if (s.find('\0') != std::string_view::npos) return std::string(s);  // (not text)
    std::string out;
    out.reserve(s.size() + s.size() / 32);
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '\n' && (i == 0 || s[i - 1] != '\r')) out += '\r';
        out += s[i];
    }
    return out;
}

u8 marks_of(std::string_view s) {
    u8 m = 0;
    for (const char c : s) m |= c == 'w' ? GitCommit::kWorking : c == 'i' ? GitCommit::kImmutable : c == 'e' ? GitCommit::kEmpty : c == 'c' ? GitCommit::kConflict : c == 'd' ? GitCommit::kDivergent : 0;
    return m;
}

}  // namespace

JjVersion parse_jj_version(std::string_view text) {
    JjVersion v;
    const size_t at = text.find("jj ");
    if (at == std::string_view::npos) return v;
    const std::string s(text.substr(at + 3));
    char* end = nullptr;
    v.major = static_cast<int>(std::strtol(s.c_str(), &end, 10));
    if (end == s.c_str() || *end != '.') return v;
    const char* minor = end + 1;
    v.minor = static_cast<int>(std::strtol(minor, &end, 10));
    v.read = end != minor;
    return v;
}

std::vector<std::string> jj_words(const std::string& program, const std::vector<std::string>& args, bool held_back) {
    // (The user's settings may wrap the log or leave the a/ and b/ out of
    // git's diffs, which are read here.)
    std::vector<std::string> words = {program, "--no-pager", "--color=never", "--config", "ui.log-word-wrap=false", "--config", "diff.git.show-path-prefix=true"};
    if (held_back)
        for (const char* off : {"fsmonitor.backend=\"none\"", "core.fsmonitor=\"none\"", "signing.behavior=\"drop\"", "git.sign-on-push=false", "git.executable-path=\"git\"",
                                "ui.diff-formatter=\":git\"", "ui.merge-editor=\":builtin\"", "ui.diff-editor=\":builtin\"", "ui.editor=\"true\"", "ui.pager=\":builtin\""})
            words.insert(words.end(), {"--config", off});
    words.insert(words.end(), args.begin(), args.end());
    return words;
}

std::string jj_file(std::string_view rel) { return "root-file:" + quoted(rel); }

std::string jj_symbol(std::string_view name, bool remote) {
    const size_t at = remote ? name.rfind('@') : std::string_view::npos;
    if (at != std::string_view::npos) return jj_symbol(name.substr(0, at)) + "@" + jj_symbol(name.substr(at + 1));
    return !name.empty() && std::ranges::all_of(name, word_char) ? std::string(name) : quoted(name);
}

std::string jj_exactly(std::string_view name) { return "exact:" + quoted(name); }

std::string jj_rev(std::string_view text) {
    if (text == "HEAD") return "@-";  // (as one who types git's name for it means)
    // (Whatever has an operator or a call in it is an expression, and names
    // jj's own reading takes are words joined by - / . + and @.)
    if (text.find_first_of("()|&~:\"' ") != std::string_view::npos || text.find("..") != std::string_view::npos) return std::string(text);
    if (std::ranges::all_of(text, [](char c) { return word_char(c) || c == '-' || c == '/' || c == '.' || c == '+' || c == '@'; })) return std::string(text);
    return jj_symbol(text);
}

std::string jj_heading(bool in_log) {
    return std::string(in_log ? "\"\\n\" ++ " : "") +
           "\"commit \" ++ commit_id ++ \"\\nChange: \" ++ change_id ++ if(conflict, \"\\nConflict: yes\") ++ \"\\nAuthor: \" ++ author.name() ++ \" <\" ++ author.email() ++ "
           "\">\\nDate:   \" ++ author.timestamp().local().format(\"%a %b %d %H:%M:%S %Y %z\") ++ \"\\n\\n\" ++ "
           "indent(\"    \", if(description, description, \"(no description set)\\n\")) ++ \"\\n\"";
}

// ---------------------------------------------------------------- reading what it said

bool parse_jj_change(std::string_view text, GitStatus* out) {
    std::string_view head = take(&text, '\x1e');
    GitStatus::Change& c = out->change;
    c.id = take(&head, '\x1f');
    c.commit = take(&head, '\x1f');
    c.parents = ids_of(take(&head, '\x1f'));
    const u8 marks = marks_of(take(&head, '\x1f'));
    c.empty = marks & GitCommit::kEmpty;
    c.conflict = marks & GitCommit::kConflict;
    c.divergent = marks & GitCommit::kDivergent;
    c.immutable = marks & GitCommit::kImmutable;
    c.description = without_end(head);
    if (c.commit.empty()) return false;
    out->repo = true;
    out->kind = VcsKind::kJj;
    out->head_full = c.parents.empty() ? std::string() : c.parents[0];
    out->head = out->head_full.substr(0, 8);
    out->merging = c.parents.size() > 1;
    std::string_view files = take(&text, '\x1d');
    while (!files.empty()) {
        std::string_view f = take(&files, '\x1e');
        GitEntry e;
        const std::string_view letter = take(&f, '\x1f');
        const std::string_view from = take(&f, '\x1f');
        e.path = f;
        e.work = letter.empty() ? 'M' : letter[0];
        if (from != f) e.from = from;
        if (!e.path.empty()) out->entries.push_back(std::move(e));
    }
    while (!text.empty()) {
        const std::string_view path = take(&text, '\x1e');
        if (path.empty()) continue;
        const auto it = std::ranges::find_if(out->entries, [&](const GitEntry& e) { return e.path == path; });
        if (it != out->entries.end()) {
            it->conflict = true;
        } else {  // (in conflict as the parent left it, not changed here)
            GitEntry e;
            e.path = path;
            e.work = 'U';
            e.conflict = true;
            out->entries.push_back(std::move(e));
        }
    }
    return true;
}

std::vector<GitCommit> parse_jj_log(std::string_view text, i64 now) {
    std::vector<GitCommit> out;
    while (!text.empty()) {
        std::string_view r = take(&text, '\x1e');
        GitCommit c;
        c.hash = take(&r, '\x1f');
        c.author = take(&r, '\x1f');
        c.time = number(take(&r, '\x1f'));
        c.when = ago_text(now - c.time);
        c.subject = take(&r, '\x1f');
        c.full = take(&r, '\x1f');
        c.parents = ids_of(take(&r, '\x1f'));
        c.refs = take(&r, '\x1f');
        c.marks = marks_of(r);
        if (c.full.empty() || zeros(c.full)) continue;
        out.push_back(std::move(c));
    }
    return out;
}

std::vector<JjBookmark> parse_jj_bookmarks(std::string_view text) {
    std::vector<JjBookmark> out;
    while (!text.empty()) {
        std::string_view line = take(&text, '\n');
        JjBookmark b;
        b.name = take(&line, '\x1f');
        b.remote = take(&line, '\x1f');
        const std::string_view how = take(&line, '\x1f');
        b.present = how.find('p') != std::string_view::npos;
        b.conflict = how.find('c') != std::string_view::npos;
        b.tracked = how.find('t') != std::string_view::npos;
        std::string_view counts = take(&line, '\x1f');
        b.ahead = static_cast<u32>(number(take(&counts, ' ')));
        b.behind = static_cast<u32>(number(counts));
        b.commit = line;
        if (!b.name.empty()) out.push_back(std::move(b));
    }
    return out;
}

std::vector<std::string> parse_jj_untracked(std::string_view status) {
    std::vector<std::string> out;
    bool in = false;
    while (!status.empty()) {
        const std::string_view line = take(&status, '\n');
        if (line == "Untracked paths:") in = true;
        else if (in && line.starts_with("? ")) out.emplace_back(line.substr(2));
        else in = false;
    }
    return out;
}

namespace {

// The bookmark nearest to the change in work (of those at the same place,
// one a server follows first), and how it stands to its server.
void name_bookmark(const std::vector<std::string>& near, const std::vector<JjBookmark>& all, GitStatus* st) {
    const auto followed = [&](const std::string& name) -> const JjBookmark* {
        const JjBookmark* first = nullptr;
        for (const JjBookmark& b : all)
            if (b.name == name && !b.remote.empty() && b.remote != "git" && b.tracked && (!first || b.remote == "origin")) first = &b;
        return first;
    };
    const JjBookmark* there = nullptr;
    for (const std::string& name : near) {
        if (st->branch.empty()) st->branch = name;
        if (!there && (there = followed(name))) st->branch = name;
    }
    if (st->branch.empty()) return;
    if (there) {
        st->upstream = there->name + "@" + there->remote;
        st->compared = there->present;
        // (The server's side is ahead by what is not here.)
        st->ahead = static_cast<int>(there->behind);
        st->behind = static_cast<int>(there->ahead);
    }
    const auto here = std::ranges::find_if(all, [&](const JjBookmark& b) { return b.remote.empty() && b.name == st->branch; });
    if (here == all.end() || here->conflict || here->commit.empty()) return;
    const GitStatus::Change& c = st->change;
    const std::string tip = (!c.empty && !c.description.empty()) || c.parents.size() != 1 ? c.commit : c.parents[0];
    st->change.bookmark_behind = here->commit != tip && here->commit != c.commit && !(c.parents.size() != 1 && c.empty);
}

}  // namespace

JjRead jj_read(const JjRun& run, const JjRepo& repo, const JjAsk& ask, const JjRead* last, const JjAsk* last_ask) {
    JjRead out;
    out.log_of = ask.log_of;
    GitStatus& st = out.status;
    const auto change = [&](bool snapshot) {
        std::vector<std::string> args = {"log", "--no-graph", "-r", "@", "-T", kChangeTemplate};
        if (!snapshot) args.insert(args.begin(), kUnseen);
        return run(args);
    };
    JjRan r = change(ask.snapshot);
    if (r.code != 0 && ask.snapshot) {
        // (The files could not be taken in, the folder being behind the
        // repository, say: what jj has is still shown, and why it is old.)
        JjRan old = change(false);
        if (old.code == 0) {
            st.notice = complaint(r);
            r = std::move(old);
        }
    }
    if (r.code != 0 || !parse_jj_change(r.out, &st)) {
        out.error = complaint(r);
        if (out.error.empty()) out.error = "jj said nothing of this repository";
        return out;
    }
    st.root = repo.root;
    st.change.colocated = repo.colocated;
    // Files jj does not take in by itself: too big ones, and those the
    // user's snapshot.auto-track leaves out.
    if (!ask.snapshot && last) {
        for (const GitEntry& e : last->status.entries)
            if (e.index == '?') st.entries.push_back(e);
    } else if (repo.auto_track != "all()" || r.err.find("Refused to snapshot") != std::string::npos) {
        for (std::string& path : parse_jj_untracked(run({"status"}).out)) {
            GitEntry e;
            e.path = std::move(path);
            e.index = e.work = '?';
            st.entries.push_back(std::move(e));
        }
    }
    const std::vector<JjOp> ops = parse_jj_ops(run({kUnseen, "op", "log", "--no-graph", "-n", "200", "-T", ops_template(repo.version)}).out);
    if (!ops.empty()) out.op = ops[0].id;
    const JjUndo undo = jj_undo_of(ops);
    if (undo.undo && !undo.undo->what.starts_with("push ")) st.change.undo = jj_op_words(undo.undo->what);
    if (undo.redo) st.change.redo = jj_op_words(undo.redo->what);
    const i64 now = static_cast<i64>(std::time(nullptr));
    out.ok = true;
    if (last && last_ask && last->ok && !out.op.empty() && last->op == out.op && last_ask->log_of == ask.log_of && last_ask->log_find == ask.log_find &&
        last_ask->log_most == ask.log_most && last->log_of == ask.log_of) {
        out.branches = last->branches;
        out.log = last->log;
        for (GitCommit& c : out.log) c.when = ago_text(now - c.time);
        out.log_more = last->log_more;
        out.tags = last->tags;
        const GitStatus& was = last->status;
        st.branch = was.branch, st.upstream = was.upstream, st.compared = was.compared;
        st.ahead = was.ahead, st.behind = was.behind;
        st.origin = was.origin, st.remotes = was.remotes;
        st.change.bookmark_behind = was.change.bookmark_behind;
        return out;
    }
    // What History shows: by default the changes that may still be
    // rewritten and the one in work, and everything they are made on.
    const auto revset = [&](const std::string& of) {
        std::string set = of == "--all" ? std::string("all()") : of.empty() ? std::string("::(mutable() | @)") : "::(" + jj_symbol(of, of.find('@') != std::string::npos) + ")";
        if (!ask.log_find.empty()) {
            const std::string text = quoted(ask.log_find);
            set = "(" + set + ") & (description(substring-i:" + text + ") | author(substring-i:" + text + ")" + (ask.find_file ? " | files(root:" + text + ")" : "") + ")";
        }
        return "(" + set + ") ~ root()";
    };
    const auto log_args = [&](const std::string& of) {
        return std::vector<std::string>{kUnseen, "log", "--no-graph", "-n", std::to_string(ask.log_most), "-r", revset(of), "-T", kLogTemplate};
    };
    JjRan log, marks, near, tags, remotes;
    {
        std::jthread a = jthread_start([&] { log = run(log_args(ask.log_of)); });
        std::jthread b = jthread_start([&] { marks = run({kUnseen, "bookmark", "list", "--all-remotes", "-T", kBookmarksTemplate}); });
        std::jthread c = jthread_start([&] { near = run({kUnseen, "log", "--no-graph", "-r", "heads(::@ & bookmarks())", "-T", "local_bookmarks.map(|b| b.name() ++ \"\\n\").join(\"\")"}); });
        std::jthread d = jthread_start([&] { tags = run({kUnseen, "tag", "list", "-T", kTagsTemplate}); });
        std::jthread e = jthread_start([&] { remotes = run({kUnseen, "git", "remote", "list"}); });
    }
    if (log.code != 0 && !ask.log_of.empty()) {  // (the bookmark has gone: the changes in work, then)
        out.log_of.clear();
        log = run(log_args({}));
    }
    if (log.code == 0) out.log = parse_jj_log(log.out, now);
    else if (st.notice.empty()) st.notice = complaint(log);
    out.log_more = out.log.size() >= ask.log_most;
    const std::vector<JjBookmark> all = parse_jj_bookmarks(marks.out);
    std::vector<std::string> names;
    for (std::string_view s = near.out; !s.empty();)
        if (const std::string_view n = take(&s, '\n'); !n.empty()) names.emplace_back(n);
    for (const JjBookmark& b : all) {
        if (!b.present || b.remote == "git") continue;
        if (b.remote.empty()) {
            out.branches.push_back({b.name, std::ranges::find(names, b.name) != names.end(), false, b.conflict});
        } else if (std::ranges::none_of(all, [&](const JjBookmark& l) { return l.remote.empty() && l.present && l.name == b.name && !l.commit.empty() && l.commit == b.commit; })) {
            out.branches.push_back({b.name + "@" + b.remote, false, true, b.conflict});  // (a server's, where it is not at the same change as the one here)
        }
    }
    std::ranges::stable_sort(out.branches, [](const GitBranch& x, const GitBranch& y) { return !x.remote && y.remote; });
    name_bookmark(names, all, &st);
    for (std::string_view s = tags.out; !s.empty();)
        if (const std::string_view n = take(&s, '\n'); !n.empty()) out.tags.emplace_back(n);
    std::ranges::reverse(out.tags);
    for (std::string_view s = remotes.out; !s.empty();) {
        std::string_view line = take(&s, '\n');
        const std::string name(take(&line, ' '));
        if (name.empty()) continue;
        st.remotes.push_back(name);
        // ("NAME URL", and where another is pushed to, "NAME URL (push: URL)")
        if (name == "origin") st.origin = line.substr(0, line.find(' '));
    }
    return out;
}

// ---------------------------------------------------------------- undoing

std::vector<JjOp> parse_jj_ops(std::string_view text) {
    std::vector<JjOp> out;
    while (!text.empty()) {
        std::string_view r = take(&text, '\x1e');
        JjOp op;
        op.id = take(&r, '\x1f');
        const std::string_view parents = take(&r, '\x1f');
        op.parent = parents.substr(0, parents.find(' '));
        op.snapshot = !take(&r, '\x1f').empty();
        op.time = number(take(&r, '\x1f'));
        op.what = take(&r, '\x1f');
        op.kept = r.find(kKeepMark) != std::string_view::npos;
        if (!op.id.empty()) out.push_back(std::move(op));
    }
    return out;
}

JjUndo jj_undo_of(const std::vector<JjOp>& ops) {
    // The actions in effect, from the oldest: an undo (a restore to an
    // operation before) goes back along them, a redo forward, and an action
    // after an undo takes the place of those undone.
    constexpr std::string_view kRestore = "restore to operation ";
    std::vector<size_t> line;                    // (indices into ops)
    size_t at = 0;                               // how many of them are in effect
    std::unordered_map<std::string_view, std::pair<size_t, size_t>> stood;  // for each operation, how many were after it, and the last of them
    for (size_t i = ops.size(); i-- > 0;) {
        const JjOp& op = ops[i];
        const std::string_view what = op.what;
        const size_t restore = what.find(kRestore);
        const auto act = [&] {
            line.resize(at);
            line.push_back(i);
            ++at;
        };
        if (what.starts_with("add workspace") || what.starts_with("initialize repo") || what.starts_with("create initial working-copy commit")) {
            line.clear();
            at = 0;
        } else if (op.snapshot || op.kept || what.starts_with("import git ") || what.starts_with("export git ") || what.starts_with("reconcile divergent operations") ||
                   what.starts_with("resolve concurrent operations")) {
            // (No action of the user's: edits, and jj keeping up with git.)
        } else if (restore != std::string_view::npos && (restore == 0 || what.starts_with("undo: ") || what.starts_with("redo: "))) {
            std::string_view id = what.substr(restore + kRestore.size());
            id = id.substr(0, id.find(' '));
            const auto it = stood.find(id);
            if (it != stood.end() && it->second.first <= line.size() && (it->second.first == 0 || line[it->second.first - 1] == it->second.second)) at = it->second.first;
            else act();
        } else {
            act();
        }
        stood[op.id] = {at, at ? line[at - 1] : 0};
    }
    JjUndo u;
    if (at) u.undo = &ops[line[at - 1]];
    if (at < line.size()) u.redo = &ops[line[at]];
    return u;
}

std::string jj_op_words(std::string_view what) {
    std::string out;
    for (size_t i = 0; i < what.size();) {
        size_t j = i;
        while (j < what.size() && std::isxdigit(static_cast<unsigned char>(what[j]))) ++j;
        if (j - i >= 32) out += what.substr(i, 8);
        else out += what.substr(i, std::max<size_t>(j - i, 1));
        i = std::max(j, i + 1);
    }
    return out;
}

bool jj_undo(const JjRun& run, const JjVersion& version, bool redo, std::string* said) {
    const auto failed = [&](const JjRan& r) {
        *said = complaint(r);
        return false;
    };
    // (The files as they are now, in the change: what is put back after.)
    const JjRan now = run({"log", "--no-graph", "-r", "@", "-T", "commit_id"});
    if (now.code != 0) return failed(now);
    const JjRan record = run({kUnseen, "op", "log", "--no-graph", "-n", "1000", "-T", ops_template(version)});
    if (record.code != 0) return failed(record);
    const std::vector<JjOp> ops = parse_jj_ops(record.out);
    const JjUndo u = jj_undo_of(ops);
    const JjOp* op = redo ? u.redo : u.undo;
    if (!op || op->parent.empty()) {
        *said = redo ? "Nothing to redo" : "Nothing to undo";
        return false;
    }
    if (!redo && op->what.starts_with("push ")) {
        *said = "The last thing done was a push, which the server keeps: it is not undone from here";
        return false;
    }
    // Before the action and after it. Files that differ between the state
    // the repository was left in then and now were edited since.
    const std::string& from = redo ? op->parent : op->id;
    const std::string& to = redo ? op->id : op->parent;
    const JjRan then = run({"--at-op", from, kUnseen, "log", "--no-graph", "-r", "@", "-T", "commit_id"});
    if (then.code != 0) return failed(then);
    std::vector<std::string> edited;
    if (then.out != now.out) {
        const JjRan d = run({kUnseen, "diff", "--from", then.out, "--to", now.out, "-T", "source.path() ++ \"\\x1f\" ++ target.path() ++ \"\\x1f\""});
        if (d.code != 0) return failed(d);
        for (std::string_view s = d.out; !s.empty();)
            if (const std::string_view path = take(&s, '\x1f'); !path.empty() && std::ranges::find(edited, path) == edited.end()) edited.emplace_back(path);
    }
    const JjRan back = run({"op", "restore", to});
    if (back.code != 0) return failed(back);
    for (size_t i = 0; i < edited.size();) {
        std::vector<std::string> args = {"--config", kKeepMark, "restore", "--from", now.out, "--to", "@"};
        for (size_t n = 0; n < 200 && i < edited.size(); ++n, ++i) args.push_back(jj_file(edited[i]));
        JjRan r = run(args);
        // (Git's times are whole seconds: the same commit made twice in one
        // is turned down, and a moment later is another.)
        for (int k = 0; k < 3 && r.code != 0 && r.err.find("Newly-created commit") != std::string::npos; ++k) {
            std::this_thread::sleep_for(std::chrono::milliseconds(700));
            r = run(args);
        }
        if (r.code != 0) {
            *said = (redo ? "Redone, but the edits made since could not be kept (they are in commit " : "Undone, but the edits made since could not be kept (they are in commit ") +
                    now.out.substr(0, 12) + "): " + complaint(r);
            return false;
        }
    }
    *said = (redo ? "Redid: " : "Undid: ") + jj_op_words(op->what);
    return true;
}

// ---------------------------------------------------------------- one file

bool diff_old_side(std::string_view diff, std::string* out) {
    out->clear();
    bool in = false;
    char last = 0;
    while (!diff.empty()) {
        const size_t nl = diff.find('\n');
        const std::string_view line = diff.substr(0, nl);
        diff = nl == std::string_view::npos ? std::string_view{} : diff.substr(nl + 1);
        if (!in) {
            if (line.starts_with("--- /dev/null") || line.starts_with("Binary files")) return false;
            in = line.starts_with("@@ ");
            continue;
        }
        if (line.starts_with("\\")) {  // (no newline at the end of the side the line before is on)
            if ((last == ' ' || last == '-') && !out->empty()) out->pop_back();
            continue;
        }
        last = line.empty() ? ' ' : line[0];
        if (last == ' ' || last == '-') out->append(line.substr(line.empty() ? 0 : 1)).push_back('\n');
    }
    return in;
}

bool jj_base(const JjRun& run, std::string_view rel, bool crlf, std::string* out) {
    const std::string file = jj_file(rel);
    JjRan r = run({kUnseen, "file", "show", "-r", "exactly(@-, 1)", file});
    if (r.code != 0) {
        if (r.code < 0 || r.err.find("No such path") != std::string::npos) return false;
        // (Several parents: what jj made of them together, which is the old
        // side of the change's own diff, or the file where it is as it was.)
        const JjRan d = run({kUnseen, "diff", "--git", "--context", "1000000", "-r", "@", file});
        if (d.code != 0) return false;
        if (d.out.empty()) {
            r = run({kUnseen, "file", "show", "-r", "@", file});
            if (r.code != 0) return false;
        } else if (!diff_old_side(d.out, &r.out)) {
            return false;
        }
    }
    *out = crlf ? with_crlf(r.out) : std::move(r.out);
    return true;
}

bool parse_jj_annotate(std::string_view text, std::string_view rel, GitBlame* out, std::string* content) {
    *out = {};
    content->clear();
    std::unordered_map<std::string, u32> seen;
    while (!text.empty()) {
        const size_t nl = text.find('\n');
        std::string_view line = text.substr(0, nl == std::string_view::npos ? nl : nl + 1);
        text = nl == std::string_view::npos ? std::string_view{} : text.substr(nl + 1);
        std::string_view f[6];
        for (std::string_view& x : f) {
            if (line.find('\x1f') == std::string_view::npos) return false;
            x = take(&line, '\x1f');
        }
        const auto [it, fresh] = seen.try_emplace(std::string(f[0]), static_cast<u32>(out->commits.size()));
        if (fresh) {
            GitBlame::Commit c;
            c.hash = f[0];
            c.author = f[1];
            c.time = std::max<i64>(number(f[2]), 1);  // (0: a line in no commit)
            c.summary = f[3].empty() ? std::string("(no description set)") : std::string(f[3]);
            c.path = rel;
            if (const std::vector<std::string> parents = ids_of(f[4]); !parents.empty()) c.previous = parents[0], c.previous_path = rel;
            out->commits.push_back(std::move(c));
        }
        out->lines.push_back(it->second);
        out->orig.push_back(static_cast<u32>(number(f[5])));
        content->append(line);
    }
    return !out->lines.empty();
}

bool jj_blame(const JjRun& run, const std::string& rev, std::string_view rel, const std::string* now, GitBlame* out, std::string* error) {
    // (jj file annotate takes a path as a shell would, from the folder it
    // runs in: the repository's own.)
    const JjRan r = run({kUnseen, "file", "annotate", "-r", rev, "-T", kAnnotateTemplate, "--", "./" + std::string(rel)});
    GitBlame got;
    std::string content;
    if (r.code != 0 || !parse_jj_annotate(r.out, rel, &got, &content)) {
        *error = complaint(r);
        return false;
    }
    if (!now) {
        *out = std::move(got);
        return true;
    }
    const auto lines = [](std::string_view t) {  // (a CRLF line is the line it is with LF)
        std::string s(t);
        std::erase(s, '\r');
        return line_hashes(std::string_view(s));
    };
    const std::vector<u64> was = lines(content), is = lines(*now);
    const u32 none = static_cast<u32>(got.commits.size());
    std::vector<u32> of(is.size(), none), orig(is.size(), 0);
    u32 old = 0, line = 0;
    const auto same = [&](u32 to) {
        for (; line < to && line < is.size() && old < got.lines.size(); ++line, ++old) of[line] = got.lines[old], orig[line] = got.orig[old];
    };
    for (const GitHunk& h : diff_lines(was, is)) {
        same(h.line);
        line = h.line + h.count;
        old = h.old_line + h.removed;
        for (u32 k = h.line; k < line && k < orig.size(); ++k) orig[k] = k + 1;
    }
    same(static_cast<u32>(is.size()));
    got.lines = std::move(of);
    got.orig = std::move(orig);
    if (std::ranges::find(got.lines, none) != got.lines.end()) {
        GitBlame::Commit c;
        c.hash = std::string(40, '0');
        c.author = "Not saved yet";
        c.path = rel;
        got.commits.push_back(std::move(c));
    }
    *out = std::move(got);
    return !out->lines.empty();
}

bool split_conflicts(std::string_view text, std::string* base, std::string* yours, std::string* theirs) {
    for (std::string* s : {base, yours, theirs}) s->clear();
    // (Markers are seven characters, more where the file has lines like them.)
    const auto marker = [](std::string_view line, char c) {
        size_t n = 0;
        while (n < line.size() && line[n] == c) ++n;
        return n >= 7 && (n == line.size() || line[n] == ' ' || line[n] == '\n' || line[n] == '\r') ? n : size_t{0};
    };
    enum { kText, kYours, kBase, kTheirs } in = kText;
    size_t len = 0;
    bool any = false, open[3] = {};  // (a side whose last line has no newline of its own)
    const auto ends_open = [](std::string_view line) { return line.find("(no terminating newline)") != std::string_view::npos; };
    while (!text.empty()) {
        const size_t nl = text.find('\n');
        const std::string_view line = text.substr(0, nl == std::string_view::npos ? nl : nl + 1);
        text = nl == std::string_view::npos ? std::string_view{} : text.substr(nl + 1);
        if (in == kText) {
            if (const size_t n = marker(line, '<')) {
                len = n;
                in = kYours;
                any = true;
                open[0] = ends_open(line);
                continue;
            }
            for (std::string* s : {base, yours, theirs}) s->append(line);
        } else if (in == kYours) {
            if (marker(line, '|') == len) open[1] = ends_open(line), in = kBase;
            else if (marker(line, '%') == len || marker(line, '+') == len || marker(line, '=') == len) return false;  // (more than two sides, which git's markers cannot show)
            else yours->append(line);
        } else if (in == kBase) {
            if (marker(line, '=') == len) in = kTheirs;
            else base->append(line);
        } else {
            if (marker(line, '>') == len) {
                open[2] = ends_open(line);
                in = kText;
                std::string* side[] = {yours, base, theirs};
                for (int i = 0; i < 3; ++i)
                    if (open[i] && side[i]->ends_with('\n')) side[i]->pop_back();
            } else {
                theirs->append(line);
            }
        }
    }
    return any && in == kText;
}

bool jj_conflict(const JjRun& run, std::string_view rel, bool crlf, std::string* base, std::string* yours, std::string* theirs, std::string* error) {
    const JjRan r = run({kUnseen, "--config", "ui.conflict-marker-style=\"git\"", "file", "show", "-r", "@", jj_file(rel)});
    if (r.code != 0) {
        *error = complaint(r);
        return false;
    }
    if (!split_conflicts(r.out, base, yours, theirs)) {
        *error = r.out.find("<<<<<<<") == std::string::npos ? std::string(rel) + " has no conflict"
                                                            : std::string(rel) + " has a conflict of more than two sides: open the file and settle it between its markers";
        return false;
    }
    if (crlf)
        for (std::string* s : {base, yours, theirs}) *s = with_crlf(*s);
    return true;
}

}  // namespace blit

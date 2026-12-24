// Staged fixes put into the commits they belong to (gitabsorb.hpp).
#include "gitabsorb.hpp"

#include <algorithm>
#include <set>
#include <unordered_map>

#include "git.hpp"

namespace blit {

namespace {

constexpr u32 kNone = ~0u;
constexpr size_t kMostCommits = 200;  // (as far back as a change is followed)

std::vector<std::string_view> split(std::string_view s, char by) {
    std::vector<std::string_view> out;
    for (size_t at = 0; at <= s.size();) {
        size_t end = s.find(by, at);
        if (end == std::string_view::npos) end = s.size();
        out.push_back(s.substr(at, end - at));
        at = end + 1;
    }
    return out;
}

// A text's lines, each with its end.
std::vector<std::string_view> lines_of(std::string_view s) {
    std::vector<std::string_view> out;
    while (!s.empty()) {
        const size_t nl = s.find('\n');
        const size_t n = nl == std::string_view::npos ? s.size() : nl + 1;
        out.push_back(s.substr(0, n));
        s.remove_prefix(n);
    }
    return out;
}

std::string counted(size_t n, const char* one, const char* many) { return std::to_string(n) + " " + (n == 1 ? one : many); }

std::string first_line(std::string_view s) { return std::string(s.substr(0, s.find('\n'))); }

bool regular(std::string_view mode) { return mode.starts_with("100"); }

bool binary(std::string_view s) { return s.find('\0') != std::string_view::npos; }

std::string_view after(std::string_view s, std::string_view prefix) { return s.starts_with(prefix) ? s.substr(prefix.size()) : std::string_view{}; }

// Every text's lines as numbers, equal for equal lines (and for no others).
struct LineIds {
    std::unordered_map<std::string_view, u64> ids;
    std::vector<u64> of(const std::vector<std::string_view>& lines) {
        std::vector<u64> out;
        out.reserve(lines.size());
        for (const std::string_view l : lines) out.push_back(ids.try_emplace(l, ids.size()).first->second);
        return out;
    }
};

}  // namespace

// ---------------------------------------------------------------- which commits are the branch's own

const char* const kBranchRefsFormat = "--format=%(HEAD)%1f%(refname)%1f%(upstream)%1f%(symref)";

BranchRefs parse_branch_refs(std::string_view text) {
    BranchRefs out;
    std::string upstream;
    std::vector<std::string> remote, local;
    std::map<std::string, std::string, std::less<>> heads;  // (a server's default branch, by the server's name)
    for (const std::string_view line : split(text, '\n')) {
        const std::vector<std::string_view> f = split(line, '\x1f');
        if (f.size() < 4) continue;
        const std::string ref(f[1]);
        if (const std::string_view name = after(ref, "refs/heads/"); !name.empty()) {
            local.push_back(ref);
            if (f[0] == "*") out.current = name, upstream = f[2];
        } else if (const std::string_view r = after(ref, "refs/remotes/"); !r.empty()) {
            if (!f[3].empty()) heads[std::string(r.substr(0, r.rfind('/')))] = f[3];
            else remote.push_back(ref);
        }
    }
    out.remotes = !remote.empty();
    for (const std::string& ref : remote) {
        const std::string_view r = std::string_view(ref).substr(13);
        const size_t slash = r.find('/');
        if (slash == std::string_view::npos) continue;
        const std::string_view server = r.substr(0, slash), name = r.substr(slash + 1);
        const auto h = heads.find(server);
        if (h != heads.end() ? h->second == ref : name == "main" || name == "master") out.trunk.push_back(ref);
        else if (ref == upstream || name == out.current) out.own.push_back(ref);
    }
    for (const std::string& ref : local)
        if ((ref == "refs/heads/main" || ref == "refs/heads/master" || ref == upstream) && ref.substr(11) != out.current) out.trunk.push_back(ref);
    return out;
}

std::vector<std::string> own_commits_only(const BranchRefs& refs) {
    std::vector<std::string> out = {"--not"};
    if (refs.remotes) {
        for (const std::string& r : refs.own) out.push_back("--exclude=" + r);
        out.push_back("--glob=refs/remotes");
    }
    for (const std::string& r : refs.trunk)
        if (r.starts_with("refs/heads/")) out.push_back(r);
    if (out.size() == 1) out.clear();
    return out;
}

// ---------------------------------------------------------------- git's output, read

namespace {

// One raw change at z[*at], and past it ("" status: none there).
bool raw_change(const std::vector<std::string_view>& z, size_t* at, RawChange* out) {
    if (*at >= z.size() || !z[*at].starts_with(':')) return false;
    const std::vector<std::string_view> f = split(z[*at].substr(1), ' ');
    ++*at;
    if (f.size() < 5 || f[4].empty() || *at >= z.size()) return false;
    *out = {std::string(f[0]), std::string(f[1]), std::string(f[2]), std::string(f[3]), f[4][0], std::string(z[*at]), {}};
    ++*at;
    if (out->status == 'R' || out->status == 'C') {
        if (*at >= z.size()) return false;
        out->path = z[*at];
        ++*at;
    } else {
        out->path = out->from;
    }
    return true;
}

}  // namespace

std::vector<RawChange> parse_raw_changes(std::string_view z) {
    const std::vector<std::string_view> f = split(z, '\0');
    std::vector<RawChange> out;
    RawChange c;
    for (size_t at = 0; raw_change(f, &at, &c);) out.push_back(std::move(c));
    return out;
}

std::map<std::string, std::vector<RawChange>> parse_raw_commits(std::string_view z) {
    const std::vector<std::string_view> f = split(z, '\0');
    std::map<std::string, std::vector<RawChange>> out;
    std::vector<RawChange>* now = nullptr;
    for (size_t at = 0; at < f.size();) {
        RawChange c;
        if (f[at].starts_with(':')) {
            if (!raw_change(f, &at, &c)) break;
            if (now) now->push_back(std::move(c));
        } else {
            if (!f[at].empty()) now = &out[std::string(f[at])];
            ++at;
        }
    }
    return out;
}

GitObjects parse_objects(std::string_view s) {
    GitObjects out;
    while (!s.empty()) {
        const size_t nl = s.find('\n');
        if (nl == std::string_view::npos) break;
        const std::vector<std::string_view> f = split(s.substr(0, nl), ' ');
        s.remove_prefix(nl + 1);
        if (f.size() != 3) continue;  // ("... missing")
        size_t n = 0;
        for (const char c : f[2]) {
            if (c < '0' || c > '9') return out;
            n = n * 10 + static_cast<size_t>(c - '0');
        }
        if (n > s.size()) break;
        out[std::string(f[0])] = std::make_shared<const std::string>(s.substr(0, n));
        s.remove_prefix(std::min(s.size(), n + 1));
    }
    return out;
}

bool parse_commit_object(std::string_view s, AbsorbCommit* out) {
    out->parents.clear();
    while (!s.empty() && s.front() != '\n') {
        const size_t nl = s.find('\n');
        if (nl == std::string_view::npos) return false;
        const std::string_view line = s.substr(0, nl);
        s.remove_prefix(nl + 1);
        // (A line that begins with a space goes on with the one before, a
        // signature's: none of these.)
        if (line.starts_with("tree ")) out->tree = line.substr(5);
        else if (line.starts_with("parent ")) out->parents.emplace_back(line.substr(7));
        else if (line.starts_with("author ")) out->author = line.substr(7);
        else if (line.starts_with("encoding ")) out->encoding = line.substr(9);
    }
    if (!s.empty()) s.remove_prefix(1);
    out->message = s;
    return !out->tree.empty() && !out->author.empty();
}

// ---------------------------------------------------------------- which commit a change belongs to

size_t AbsorbPlan::taken() const {
    return static_cast<size_t>(std::ranges::count_if(hunks, [](const AbsorbHunk& h) { return h.taken(); }));
}

size_t AbsorbPlan::into() const {
    std::set<int> s;
    for (const AbsorbHunk& h : hunks)
        if (h.taken()) s.insert(h.commit);
    return s.size();
}

int absorb_first(const AbsorbPlan& plan) {
    int first = -1;
    for (const AbsorbHunk& h : plan.hunks)
        if (h.taken() && (first < 0 || h.commit < first)) first = h.commit;
    return first;
}

bool AbsorbPlan::changes_pushed() const {
    const int first = absorb_first(*this);
    return first >= 0 && std::any_of(commits.begin() + first, commits.end(), [](const AbsorbCommit& c) { return c.pushed; });
}

namespace {

// One staged file's changes, followed back.
struct Follow {
    AbsorbPlan& plan;
    const RawChange& file;
    LineIds ids;

    std::string_view text(const std::string& id) const {
        const auto it = plan.objects.find(id);
        return it == plan.objects.end() ? std::string_view{} : std::string_view(*it->second);
    }

    std::string named(const std::set<int>& commits) const {
        std::string s;
        size_t i = 0;
        for (const int c : commits) s += (i ? ++i == commits.size() ? " and " : ", " : (++i, "")) + plan.commits[static_cast<size_t>(c)].hash;
        return s;
    }

    void run() {
        const std::string_view was = text(file.old_id), now = text(file.new_id);
        const std::vector<std::string_view> a = lines_of(was), b = lines_of(now);
        const std::vector<u64> head = ids.of(a);
        std::vector<AbsorbHunk> hunks;
        for (const GitHunk& g : diff_lines(head, ids.of(b))) {
            AbsorbHunk h;
            h.path = file.path;
            h.old_line = g.old_line;
            h.new_line = g.line;
            for (u32 i = 0; i < g.removed; ++i) h.gone.emplace_back(a[g.old_line + i]);
            for (u32 i = 0; i < g.count; ++i) h.added.emplace_back(b[g.line + i]);
            for (u32 i = std::min(g.line, 2u); i > 0; --i) h.before.emplace_back(b[g.line - i]);
            for (u32 i = g.line + g.count; i < b.size() && i < g.line + g.count + 2; ++i) h.after.emplace_back(b[i]);
            hunks.push_back(std::move(h));
        }
        follow(head, hunks);
        for (AbsorbHunk& h : hunks) plan.hunks.push_back(std::move(h));
    }

    // Back through the commits, the newest first: for each line of the last
    // commit's text, where it was in each version and which commit it came
    // in with; for each place between two lines, the commit that made them
    // neighbours by taking out what was between them.
    void follow(const std::vector<u64>& head, std::vector<AbsorbHunk>& hunks) {
        const size_t n = head.size(), commits = plan.commits.size();
        std::vector<u32> at(n);            // where each line is in the version looked at (kNone: it is not in it)
        std::vector<int> came(n, -1);      // the commit it came in with (-1: before the branch's own)
        std::vector<int> joined(n + 1, -1);  // the commit that made lines g-1 and g neighbours
        std::vector<u8> apart(n + 1, 0);     // (they are not, in the version looked at; or one is not in it)
        for (size_t i = 0; i < n; ++i) at[i] = static_cast<u32>(i);
        std::vector<std::vector<u32>> places(hunks.size(), std::vector<u32>(commits, kNone));
        std::vector<AbsorbPlan::Version> versions(commits);
        std::string path = file.path, mode = file.old_mode, id = file.old_id;
        std::vector<u64> text_now = head;
        int made = -1;  // the commit the file itself came in with
        for (size_t c = commits; c-- > 0;) {
            versions[c] = {path, mode, id};
            for (size_t k = 0; k < hunks.size(); ++k) places[k][c] = place(hunks[k], at);
            const auto& changes = plan.commits[c].changes;
            const auto ch = std::ranges::find_if(changes, [&](const RawChange& r) { return r.path == path && r.status != 'D'; });
            if (ch == changes.end()) continue;
            const bool new_here = ch->status == 'A' || !regular(ch->old_mode) || !plan.objects.contains(ch->old_id);
            if (new_here) {
                for (size_t i = 0; i < n; ++i)
                    if (at[i] != kNone) at[i] = kNone, came[i] = static_cast<int>(c);
                made = static_cast<int>(c);
                break;
            }
            std::vector<u64> before = ids.of(lines_of(text(ch->old_id)));
            const std::vector<GitHunk> diff = diff_lines(before, text_now);
            // (at is in order: one walk along both.)
            size_t d = 0;
            i64 shift = 0;
            for (size_t i = 0; i < n; ++i) {
                if (at[i] == kNone) continue;
                while (d < diff.size() && diff[d].line + diff[d].count <= at[i]) shift += static_cast<i64>(diff[d].removed) - diff[d].count, ++d;
                if (d < diff.size() && at[i] >= diff[d].line) at[i] = kNone, came[i] = static_cast<int>(c);
                else at[i] = static_cast<u32>(at[i] + shift);
            }
            for (size_t g = 0; g <= n; ++g) {
                if (apart[g]) continue;
                const bool top = g == 0, end = g == n;
                if ((!top && at[g - 1] == kNone) || (!end && at[g] == kNone)) {
                    apart[g] = 1;
                    continue;
                }
                const u32 next_to = top ? 0 : at[g - 1] + 1, next = end ? static_cast<u32>(before.size()) : at[g];
                if (next_to != next) apart[g] = 1, joined[g] = static_cast<int>(c);
            }
            text_now = std::move(before);
            path = ch->from;
            mode = ch->old_mode;
            id = ch->old_id;
        }
        plan.versions[file.path] = std::move(versions);
        for (size_t k = 0; k < hunks.size(); ++k) {
            decide(hunks[k], came, joined, made);
            if (hunks[k].commit >= 0) hunks[k].at.assign(places[k].begin() + hunks[k].commit, places[k].end());
        }
    }

    // Where a change goes in the version `at` is of: where its first line
    // is, or, one that only adds lines, after the line before it (else before
    // the one after it).
    static u32 place(const AbsorbHunk& h, const std::vector<u32>& at) {
        if (!h.gone.empty()) return at[h.old_line];
        if (h.old_line > 0 && at[h.old_line - 1] != kNone) return at[h.old_line - 1] + 1;
        if (h.old_line < at.size()) return at[h.old_line];
        return at.empty() ? 0 : kNone;
    }

    void decide(AbsorbHunk& h, const std::vector<int>& came, const std::vector<int>& joined, int made) const {
        std::set<int> of;
        bool older = false;
        if (!h.gone.empty()) {
            const size_t first = h.old_line, last = first + h.gone.size();
            for (size_t i = first; i < last; ++i)
                if (came[i] < 0) older = true;
                else of.insert(came[i]);
            for (size_t g = first + 1; g < last; ++g)
                if (joined[g] >= 0) of.insert(joined[g]);
            if (older) {
                h.why = of.empty() ? "its lines are older than the branch's own commits" : "its lines are of " + named(of) + " and of older commits";
                return;
            }
        } else {
            // (Lines only added: beside a commit's line, or where a commit
            // took some out. The older line on the other side has no say.)
            const size_t g = h.old_line;
            if (g > 0 && came[g - 1] >= 0) of.insert(came[g - 1]);
            if (g < came.size() && came[g] >= 0) of.insert(came[g]);
            if (joined[g] >= 0) of.insert(joined[g]);
            if (came.empty() && made >= 0) of.insert(made);
            if (of.empty()) {
                h.why = "it is among lines older than the branch's own commits";
                return;
            }
        }
        if (of.size() > 1) h.why = (h.gone.empty() ? "it is between lines of " : "its lines are of ") + named(of);
        else h.commit = *of.begin();
    }
};

}  // namespace

void absorb_plan(AbsorbPlan* plan, const std::vector<RawChange>& staged) {
    plan->hunks.clear();
    plan->versions.clear();
    for (const RawChange& f : staged) {
        auto stays = [&](const char* why) {
            AbsorbHunk h;
            h.path = f.path;
            h.why = why;
            plan->hunks.push_back(std::move(h));
        };
        const auto was = plan->objects.find(f.old_id), now = plan->objects.find(f.new_id);
        if (f.status == 'A') stays("a new file");
        else if (f.status == 'D') stays("the file is deleted");
        else if (!regular(f.old_mode) || !regular(f.new_mode)) stays("not a text file");
        else if (f.old_id == f.new_id) stays("only its mode changes");
        else if (was == plan->objects.end() || now == plan->objects.end()) stays("git has not all of its text here");
        else if (binary(*was->second) || binary(*now->second)) stays("a binary file");
        else Follow{*plan, f, {}}.run();
    }
}

// ---------------------------------------------------------------- the plan, shown

i64 AbsorbPage::line_of_hunk(int hunk) const {
    const auto it = std::ranges::find_if(lines, [&](const Line& l) { return l.hunk == hunk; });
    return it == lines.end() ? -1 : it - lines.begin();
}

AbsorbPage absorb_page(const AbsorbPlan& plan) {
    AbsorbPage p;
    auto add = [&](std::string_view s, u8 st) {
        if (s.empty()) return;
        if (p.style.empty() ? st != 0 : p.style.back() != st) p.off.push_back(static_cast<u32>(p.text.size())), p.style.push_back(st);
        p.text += s;
    };
    auto line = [&](int commit = -1, int hunk = -1) {
        add("\n", 0);
        p.lines.push_back({commit, hunk});
    };
    const size_t taken = plan.taken(), stay = plan.hunks.size() - taken;
    if (taken) {
        add(counted(taken, "staged change goes", "staged changes go") + " into " + counted(plan.into(), "commit", "commits") +
                (stay ? ", " + std::to_string(stay) + (stay == 1 ? " stays staged" : " stay staged") : ""),
            0);
        line();
        add("a absorbs them \xC2\xB7 x leaves one out or takes it in \xC2\xB7 Enter goes to it, or shows a commit", 4), line();
    } else {
        add("No staged change can be put into a commit of the branch's own", 0), line();
        add("They stay staged \xC2\xB7 x takes in one left out \xC2\xB7 Enter goes to one", 4), line();
    }
    auto hunk = [&](int i, int commit) {
        const AbsorbHunk& h = plan.hunks[static_cast<size_t>(i)];
        add("  " + h.path, 0);
        const bool lines_known = !h.gone.empty() || !h.added.empty();
        if (lines_known) add(":" + std::to_string(h.new_line + 1), 4);
        if (h.left_out) add("  \xC2\xB7 left out", 4);
        else if (!h.why.empty()) add("  \xC2\xB7 " + h.why, 4);
        line(commit, i);
        constexpr size_t kMost = 40;
        auto rows = [&](const std::vector<std::string>& ls, const char* sign, u8 st) {
            for (size_t k = 0; k < ls.size() && k < kMost; ++k) {
                std::string_view l = ls[k];
                while (!l.empty() && (l.back() == '\n' || l.back() == '\r')) l.remove_suffix(1);
                add(std::string("    ") + sign + std::string(l), st), line(commit, i);
            }
            if (ls.size() > kMost) add("    \xE2\x80\xA6 " + counted(ls.size() - kMost, "more line", "more lines"), 4), line(commit, i);
        };
        rows(h.before, " ", 4);
        rows(h.gone, "-", 2);
        rows(h.added, "+", 1);
        rows(h.after, " ", 4);
    };
    for (int c = static_cast<int>(plan.commits.size()); c-- > 0;) {
        if (std::ranges::none_of(plan.hunks, [&](const AbsorbHunk& h) { return h.taken() && h.commit == c; })) continue;
        const AbsorbCommit& k = plan.commits[static_cast<size_t>(c)];
        line();
        add(k.hash, 3), add("  " + k.subject, 0);
        if (k.pushed) add("  \xC2\xB7 pushed to " + plan.server + " already", 4);
        line(c);
        for (int i = 0; i < static_cast<int>(plan.hunks.size()); ++i)
            if (plan.hunks[static_cast<size_t>(i)].taken() && plan.hunks[static_cast<size_t>(i)].commit == c) hunk(i, c);
    }
    if (stay) {
        line();
        add("Stays staged", 3), line();
        for (int i = 0; i < static_cast<int>(plan.hunks.size()); ++i)
            if (!plan.hunks[static_cast<size_t>(i)].taken()) hunk(i, -1);
    }
    if (!p.text.empty()) p.text.pop_back();
    return p;
}

// ---------------------------------------------------------------- the commits written again

namespace {

// A path as fast-import reads one.
std::string quoted(std::string_view path) {
    std::string s = "\"";
    for (const char c : path) {
        if (c == '"' || c == '\\') s += '\\', s += c;
        else if (c == '\n') s += "\\n";
        else s += c;
    }
    return s + "\"";
}

std::string data_block(std::string_view s) { return "data " + std::to_string(s.size()) + "\n" + std::string(s) + "\n"; }

// A file as commit `c` has it, with the changes taken by it and the commits
// before it ("" and false: none is in it).
bool text_with(const AbsorbPlan& plan, const std::string& path, int c, const std::string& id, std::string* out) {
    std::vector<const AbsorbHunk*> in;
    for (const AbsorbHunk& h : plan.hunks)
        if (h.path == path && h.taken() && h.commit <= c) in.push_back(&h);
    const auto obj = plan.objects.find(id);
    if (in.empty() || obj == plan.objects.end()) return false;
    const std::vector<std::string_view> was = lines_of(*obj->second);
    out->clear();
    // (Text after a line with no end of its own: it is given one, as a last
    // line of the text it is from may be in the middle of this one.)
    auto put = [&](std::string_view l) {
        if (!out->empty() && out->back() != '\n') *out += '\n';
        *out += l;
    };
    size_t at = 0;
    for (const AbsorbHunk* h : in) {  // (in order: the changes of a text are, in all its versions)
        const size_t to = h->at[static_cast<size_t>(c - h->commit)];
        for (; at < to && at < was.size(); ++at) put(was[at]);
        for (const std::string& l : h->added) put(l);
        at = to + h->gone.size();
    }
    for (; at < was.size(); ++at) put(was[at]);
    return true;
}

}  // namespace

std::string absorb_stream(const AbsorbPlan& plan, const std::string& committer) {
    const int first = absorb_first(plan);
    if (first < 0) return {};
    constexpr const char* kRef = "refs/blit/absorb";  // (named while it runs, never written)
    std::string s;
    std::set<std::string> paths;
    for (const AbsorbHunk& h : plan.hunks)
        if (h.taken()) paths.insert(h.path);
    for (int c = first; c < static_cast<int>(plan.commits.size()); ++c) {
        const AbsorbCommit& k = plan.commits[static_cast<size_t>(c)];
        s += std::string("commit ") + kRef + "\nmark :" + std::to_string(c - first + 1) + "\n";
        s += "author " + k.author + "\ncommitter " + committer + "\n";
        if (!k.encoding.empty()) s += "encoding " + k.encoding + "\n";
        s += data_block(k.message);
        if (c > first) s += "from :" + std::to_string(c - first) + "\n";
        else if (!k.parents.empty()) s += "from " + k.parents[0] + "\n";
        s += "M 040000 " + k.tree + " \"\"\n";  // (all the commit had, then the files that change)
        for (const std::string& path : paths) {
            const AbsorbPlan::Version& v = plan.versions.at(path)[static_cast<size_t>(c)];
            std::string text;
            if (v.id.empty() || !text_with(plan, path, c, v.id, &text)) continue;
            s += "M " + v.mode + " inline " + quoted(v.path) + "\n" + data_block(text);
        }
        s += "\nget-mark :" + std::to_string(c - first + 1) + "\n";
    }
    s += std::string("reset ") + kRef + "\n\ndone\n";
    return s;
}

namespace {

std::string said_by(const GitRan& r) {
    std::string s = r.err.empty() ? r.out : r.err;
    while (!s.empty() && (s.back() == '\n' || s.back() == ' ')) s.pop_back();
    return s.empty() ? "git failed" : s;
}

const std::vector<std::string> kStaged = {"diff-index", "--cached", "--raw", "-z", "--no-renames", "--no-abbrev", "HEAD", "--"};

std::vector<std::string_view> lines_said(std::string_view s) {
    std::vector<std::string_view> out = split(s, '\n');
    std::erase_if(out, [](std::string_view l) { return l.empty(); });
    return out;
}

}  // namespace

bool absorb_read(const GitCaller& git, AbsorbPlan* plan, std::string* why) {
    *plan = {};
    auto run = [&](const std::vector<std::string>& args, std::string_view input, std::string* out) {
        GitRan r = git(args, input, {});
        if (r.code != 0) return *why = said_by(r), false;
        *out = std::move(r.out);
        return true;
    };
    std::string out;
    if (git({"rev-parse", "-q", "--verify", "HEAD"}, {}, {}).code != 0) return *why = "There is no commit yet to put them into", false;
    if (!run(kStaged, {}, &plan->staged)) return false;
    const std::vector<RawChange> staged = parse_raw_changes(plan->staged);
    if (staged.empty()) return *why = "Nothing is staged to put into the branch's commits", false;
    if (std::ranges::any_of(staged, [](const RawChange& c) { return c.status == 'U'; })) return *why = "There are conflicts: settle them first", false;

    if (!run({"for-each-ref", kBranchRefsFormat, "refs/heads", "refs/remotes"}, {}, &out)) return false;
    const BranchRefs refs = parse_branch_refs(out);
    std::vector<std::string> args = {"log", "--first-parent", "-n", std::to_string(kMostCommits), "--format=%H%x1f%h%x1f%P%x1f%s", "HEAD"};
    for (std::string& a : own_commits_only(refs)) args.push_back(std::move(a));
    args.push_back("--");
    if (!run(args, {}, &out)) return false;
    std::string asked, wanted;
    for (const std::string_view l : lines_said(out)) {
        const std::vector<std::string_view> f = split(l, '\x1f');
        if (f.size() < 4) continue;
        if (f[2].find(' ') != std::string_view::npos) break;  // (a merge: the ones before it are not written again)
        AbsorbCommit c;
        c.full = f[0], c.hash = f[1], c.subject = f[3];
        if (!f[2].empty()) c.parents.emplace_back(f[2]);
        asked += c.full + "\n";
        plan->commits.insert(plan->commits.begin(), std::move(c));
    }
    if (plan->commits.empty())
        return *why = "The branch has no commits of its own to put them into: the last one is a merge, or on " +
                      (refs.remotes ? std::string("the server's branches") : "another branch") + " already",
               false;
    plan->head = plan->commits.back().full;
    if (!refs.own.empty()) {
        plan->server = refs.own[0].substr(13);
        args = {"rev-list", "--first-parent", "HEAD", "--not"};
        args.insert(args.end(), refs.own.begin(), refs.own.end());
        args.push_back("--");
        if (!run(args, {}, &out)) return false;
        std::set<std::string, std::less<>> here;
        for (const std::string_view l : lines_said(out)) here.emplace(l);
        for (AbsorbCommit& c : plan->commits) c.pushed = !here.contains(c.full);
    }

    if (!run({"diff-tree", "--stdin", "--root", "-r", "-M", "--raw", "-z", "--no-abbrev"}, asked, &out)) return false;
    std::map<std::string, std::vector<RawChange>> changes = parse_raw_commits(out);
    // The versions of the staged files alone, by their names then.
    std::set<std::string> ids;
    for (AbsorbCommit& c : plan->commits) c.changes = std::move(changes[c.full]);
    for (const RawChange& f : staged) {
        if (!regular(f.old_mode) || !regular(f.new_mode)) continue;
        ids.insert(f.old_id), ids.insert(f.new_id);
        std::string path = f.path;
        for (size_t c = plan->commits.size(); c-- > 0;)
            for (const RawChange& r : plan->commits[c].changes) {
                if (r.path != path || r.status == 'D') continue;
                if (regular(r.old_mode)) ids.insert(r.old_id);
                path = r.from;
                break;
            }
    }
    wanted = asked;
    for (const std::string& id : ids) wanted += id + "\n";
    if (!run({"cat-file", "--batch"}, wanted, &out)) return false;
    plan->objects = parse_objects(out);
    for (size_t i = plan->commits.size(); i-- > 0;) {
        AbsorbCommit& c = plan->commits[i];
        const std::vector<std::string> shown = c.parents;
        const auto it = plan->objects.find(c.full);
        if (it == plan->objects.end() || !parse_commit_object(*it->second, &c)) return *why = "Cannot read the commit " + c.hash, false;
        plan->objects.erase(it);
        // (Where a shallow clone ends, a commit's parent is not here, and
        // what it changed cannot be told: it is as one before the branch's.)
        if (c.parents != shown) {
            plan->commits.erase(plan->commits.begin(), plan->commits.begin() + static_cast<std::ptrdiff_t>(i) + 1);
            break;
        }
    }
    if (plan->commits.empty()) return *why = "The commits before the last one are not in this shallow clone", false;
    absorb_plan(plan, staged);
    return true;
}

bool absorb_apply(const GitCaller& git, const AbsorbPlan& plan, bool* moved, std::string* said) {
    *moved = false;
    const int first = absorb_first(plan);
    if (first < 0) return *said = "No change to put into a commit", false;
    const GitRan head = git({"rev-parse", "-q", "--verify", "HEAD"}, {}, {}), staged = git(kStaged, {}, {});
    if (head.code != 0 || staged.code != 0) return *said = said_by(head.code ? head : staged), false;
    if (first_line(head.out) != plan.head || staged.out != plan.staged) return *moved = true, false;
    const GitRan who = git({"var", "GIT_COMMITTER_IDENT"}, {}, {});
    if (who.code != 0) return *said = said_by(who), false;
    const GitRan r = git({"fast-import", "--quiet", "--done", "--date-format=raw"}, absorb_stream(plan, first_line(who.out)), {});
    if (r.code != 0) return *said = said_by(r), false;
    std::vector<std::string> made;
    for (const std::string_view l : lines_said(r.out)) made.emplace_back(l);
    if (made.size() != plan.commits.size() - static_cast<size_t>(first)) return *said = "git fast-import did not write every commit", false;
    // Commits are signed as git commit would sign them (fast-import does
    // not): made once more from the same trees.
    if (first_line(git({"config", "--type=bool", "--get", "commit.gpgsign"}, {}, {}).out) == "true") {
        std::string parent;
        for (size_t i = 0; i < made.size(); ++i) {
            const AbsorbCommit& k = plan.commits[static_cast<size_t>(first) + i];
            if (i == 0 && !k.parents.empty()) parent = k.parents[0];
            const size_t lt = k.author.find('<'), gt = k.author.rfind('>');
            if (lt == std::string::npos || gt == std::string::npos || gt < lt) return *said = "Cannot read who wrote " + k.hash, false;
            std::vector<std::string> args;
            if (!k.encoding.empty()) args = {"-c", "i18n.commitEncoding=" + k.encoding};
            args.insert(args.end(), {"commit-tree", "-S", made[i] + "^{tree}"});
            if (!parent.empty()) args.insert(args.end(), {"-p", parent});
            args.insert(args.end(), {"-F", "-"});
            const std::vector<std::string> env = {"GIT_AUTHOR_NAME=" + k.author.substr(0, lt ? lt - 1 : 0), "GIT_AUTHOR_EMAIL=" + k.author.substr(lt + 1, gt - lt - 1),
                                                  "GIT_AUTHOR_DATE=@" + k.author.substr(std::min(k.author.size(), gt + 2))};
            const GitRan s = git(args, k.message, env);
            if (s.code != 0) return *said = "The commits could not be signed, so nothing changed: " + said_by(s), false;
            parent = made[i] = first_line(s.out);
        }
    }
    const std::string what = counted(plan.taken(), "change", "changes") + " into " + counted(plan.into(), "commit", "commits");
    const GitRan u = git({"update-ref", "-m", "absorb: " + what, "HEAD", made.back(), plan.head}, {}, {});
    if (u.code != 0) return *said = said_by(u), false;
    *said = "Absorbed " + what;
    return true;
}

}  // namespace blit

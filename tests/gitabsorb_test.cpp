// Staged changes and the commits they belong to (gitabsorb.hpp): a branch's
// history given as its files' texts, each staged change followed back to its
// commit or left as unclear, and what every commit is written again with;
// which commits are the branch's own; git's raw diffs and objects read.
#include <cstdio>
#include <string>
#include <vector>

#include "gitabsorb.hpp"

using namespace blit;

static int failed = 0;

static void check(const std::string& what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what.c_str(), want.c_str(), got.c_str());
    ++failed;
}

namespace {

// A file's text before the branch, after each of its commits, and staged.
// (A step may rename it: "new name\x1f text".)
struct History {
    AbsorbPlan plan;
    std::vector<RawChange> staged;

    std::string blob(const std::string& text) {
        const std::string id = "blob" + std::to_string(plan.objects.size());
        plan.objects[id] = std::make_shared<const std::string>(text);
        return id;
    }
    // (from "-": the first commit makes the file.)
    void file(const std::string& path, const std::vector<std::string>& texts, const std::vector<std::string>& paths = {}) {
        const size_t commits = texts.size() - 2;
        while (plan.commits.size() < commits) {
            AbsorbCommit c;
            c.hash = std::string(1, static_cast<char>('A' + plan.commits.size()));
            c.full = c.hash + "full";
            c.subject = "Commit " + c.hash;
            c.tree = "tree" + c.hash;
            c.author = "Ada <ada@example.invalid> 1 +0000";
            c.message = c.subject + "\n";
            c.parents = {plan.commits.empty() ? "base" : plan.commits.back().full};
            plan.commits.push_back(c);
        }
        std::string id = texts[0] == "-" ? "" : blob(texts[0]);
        auto name = [&](size_t i) { return paths.empty() ? path : paths[i]; };
        for (size_t i = 0; i < commits; ++i) {
            if (texts[i + 1] == texts[i] && name(i + 1) == name(i)) continue;
            const std::string to = blob(texts[i + 1]);
            RawChange r{"100644", "100644", id, to, 'M', name(i), name(i + 1)};
            if (id.empty()) r.status = 'A', r.old_mode = "000000", r.old_id = "0000";
            else if (r.from != r.path) r.status = 'R';
            plan.commits[i].changes.push_back(r);
            id = to;
        }
        staged.push_back({"100644", "100644", id, blob(texts.back()), 'M', path, path});
    }
    // Each change as "line>commit" or "line?why".
    std::string where() {
        absorb_plan(&plan, staged);
        std::string s;
        for (const AbsorbHunk& h : plan.hunks) {
            s += (s.empty() ? "" : "; ") + std::to_string(h.new_line + 1);
            s += h.commit >= 0 ? ">" + plan.commits[static_cast<size_t>(h.commit)].hash : "?" + h.why;
        }
        return s;
    }
    // What the commits written again hold of the files, "A path=text", their
    // lines joined by "/".
    std::string written() {
        const std::string s = absorb_stream(plan, "Bo <bo@example.invalid> 2 +0000");
        std::string out, commit;
        for (size_t at = 0; at < s.size();) {
            const size_t nl = s.find('\n', at);
            const std::string line = s.substr(at, nl - at);
            at = nl + 1;
            if (line.starts_with("M 040000 tree")) commit = line.substr(13, 1);
            if (line.starts_with("M 100644 inline ")) out += (out.empty() ? "" : " ") + commit + " " + line.substr(16) + "=";
            if (!line.starts_with("data ")) continue;
            const size_t n = static_cast<size_t>(std::stoul(line.substr(5)));
            std::string text = s.substr(at, n);
            at += n + 1;
            if (text.starts_with("Commit ")) continue;
            for (char& c : text)
                if (c == '\n') c = '/';
            out += text;
        }
        return out;
    }
};

std::string where(const std::vector<std::string>& texts) {
    History h;
    h.file("f", texts);
    return h.where();
}

void changes_followed() {
    {
        History h;
        h.file("f", {"1\n2\n3\n4\n5\n6\n", "1\nTWO\n3\n4\n5\n6\n", "0\n1\nTWO\n3\n4\nFIVE\n6\n", "0\n1\nTwo\n3\n4\nFive\n6\n"});
        check("each change to the commit that wrote its line", h.where(), "3>A; 6>B");
        check("each commit written with its own, the later ones with both", h.written(), "A \"f\"=1/Two/3/4/5/6/ B \"f\"=0/1/Two/3/4/Five/6/");
        h.plan.hunks[0].left_out = true;
        check("one left out: only the commits from the other's on", h.written(), "B \"f\"=0/1/TWO/3/4/Five/6/");
    }
    check("a line older than the branch's commits", where({"1\n2\n3\n", "1\n2\nC\n", "One\n2\nC\n"}), "1?its lines are older than the branch's own commits");
    check("lines of two commits", where({"1\n2\n", "A\n2\n", "A\nB\n", "a\nb\n"}), "1?its lines are of A and B");
    check("lines of a commit and older ones", where({"1\n2\n", "A\n2\n", "a\nb\n"}), "1?its lines are of A and of older commits");
    check("a line added under a commit's", where({"1\n2\n", "1\nA\n2\n", "1\nA\na\n2\n"}), "3>A");
    check("and above one", where({"1\n2\n", "1\nA\n2\n", "1\na\nA\n2\n"}), "2>A");
    check("a line added between two commits' lines", where({"1\n", "1\nA\n", "1\nA\nB\n", "1\nA\nx\nB\n"}), "3?it is between lines of A and B");
    check("one added among older lines", where({"1\n2\n3\n", "1\n2\n3\nA\n", "1\nx\n2\n3\nA\n"}), "2?it is among lines older than the branch's own commits");
    check("one put back where a commit took it out", where({"1\n2\n3\n", "1\n3\n", "1\n2\n3\n"}), "2>A");
    check("and at the end", where({"1\n2\n3\n", "1\n2\n", "1\n2\n3\n"}), "3>A");
    check("lines taken out", where({"1\n2\n", "1\nA\nA2\n2\n", "1\n2\n"}), "2>A");
    check("lines a later commit made neighbours", where({"1\n", "a\nb\nc\n1\n", "a\nc\n1\n", "x\ny\n1\n"}), "1?its lines are of A and B");
    {
        History h;
        h.file("f", {"1\n2\n3\n", "1\n2\n3\nA\nz\n", "1\n2\n3\nA\n", "1\n2\n3\nA\nmore\n"});
        check("after a line another commit later made the last", h.where(), "5?it is between lines of A and B");
    }
    {
        History h;
        h.file("f", {"-", "a\nb\n", "a\nb\nc\n", "a\nB\nc\n"});
        check("a file a commit made", h.where(), "2>A");
        check("written in it and after", h.written(), "A \"f\"=a/B/ B \"f\"=a/B/c/");
    }
    {
        History h;
        h.file("f", {"-", "", "", "a\n"});
        check("a line in the empty file a commit made", h.where(), "1>A");
    }
    {
        History h;
        h.file("new", {"1\n2\n", "1\nA\n", "1\nA\n", "1\na\n"}, {"old", "old", "new"});
        check("a file renamed since", h.where(), "2>A");
        check("written under its name then, and now", h.written(), "A \"old\"=1/a/ B \"new\"=1/a/");
    }
    {
        History h;
        h.file("f", {"1\n", "1\nA", "1\nA\nB\n", "1\na\nB\n"});
        check("(a last line with no end, given one by the next commit, is the next's)", h.where(), "2>B");
    }
    {
        History h;
        h.file("f", {"1\n", "1\nA\nz\n", "1\nA\n", "1\na"});
        check("a last line whose end was taken off", h.where(), "2>A");
        check("has one again where lines came after it", h.written(), "A \"f\"=1/a/z/ B \"f\"=1/a");
    }
    {
        History h;
        h.file("f", {"1\n", "A\n", "A\0b\n"});
        h.staged.push_back({"100644", "000000", "blob0", "0000", 'D', "gone", "gone"});
        h.staged.push_back({"000000", "100644", "0000", "blob0", 'A', "made", "made"});
        h.staged.push_back({"120000", "120000", "blob0", "blob1", 'M', "link", "link"});
        h.staged.push_back({"100644", "100755", "blob0", "blob0", 'M', "mode", "mode"});
        h.plan.objects["bin"] = std::make_shared<const std::string>(std::string("a\0b", 3));
        h.staged.push_back({"100644", "100644", "blob0", "bin", 'M', "bin", "bin"});
        check("whole files that stay", h.where(), "1>A; 1?the file is deleted; 1?a new file; 1?not a text file; 1?only its mode changes; 1?a binary file");
    }
}

// Random histories: in every commit a change is written into, the lines it
// takes out are there, in order and none twice.
void changes_in_place() {
    u32 seed = 7;
    auto roll = [&](size_t n) {
        seed = seed * 1103515245 + 12345;
        return static_cast<size_t>(seed >> 16) % n;
    };
    size_t taken = 0, unclear = 0;
    for (int round = 0; round < 400; ++round) {
        std::vector<std::string> now;
        for (size_t i = roll(12); i > 0; --i) now.push_back(std::string(1, static_cast<char>('a' + roll(6))) + "\n");
        std::vector<std::string> texts;
        auto keep = [&] {
            texts.emplace_back();
            for (const std::string& l : now) texts.back() += l;
        };
        keep();
        for (size_t step = 2 + roll(5); step > 0; --step) {
            for (size_t e = 1 + roll(3); e > 0; --e) {
                const size_t at = roll(now.size() + 1);
                const std::string l = std::string(1, static_cast<char>('a' + roll(12))) + "\n";
                if (at < now.size() && roll(3) == 0) now.erase(now.begin() + static_cast<std::ptrdiff_t>(at));
                else if (at < now.size() && roll(2) == 0) now[at] = l;
                else now.insert(now.begin() + static_cast<std::ptrdiff_t>(at), l);
            }
            keep();
        }
        History h;
        h.file("f", texts);
        h.where();
        for (size_t c = 0; c < h.plan.commits.size(); ++c) {
            const std::string& text = *h.plan.objects.at(h.plan.versions.at("f")[c].id);
            size_t from = 0;
            for (const AbsorbHunk& k : h.plan.hunks) {
                if (!k.taken() || static_cast<size_t>(k.commit) > c) continue;
                const size_t at = k.at[c - static_cast<size_t>(k.commit)];
                std::string gone;
                for (const std::string& l : k.gone) gone += l;
                // (Each line is two bytes.)
                if (at < from || at * 2 > text.size() || text.substr(at * 2, gone.size()) != gone)
                    return check("a change's place in round " + std::to_string(round) + ", commit " + std::to_string(c), std::to_string(at), gone);
                from = at + k.gone.size();
            }
        }
        for (const AbsorbHunk& k : h.plan.hunks) ++(k.taken() ? taken : unclear);
    }
    check("(some of each)", taken > 200 && unclear > 100 ? "yes" : std::to_string(taken) + " " + std::to_string(unclear), "yes");
}

void page_shown() {
    History h;
    h.file("f", {"1\n2\n3\n", "1\nA\n3\n", "one\na\n3\n"});
    h.file("g", {"1\n2\n3\n4\n", "1\nA\n3\n4\n", "1\na\n3\n4\n"});
    h.where();
    h.plan.commits[0].pushed = true;
    h.plan.server = "origin/side";
    const AbsorbPage p = absorb_page(h.plan);
    check("the tab", p.text,
          "1 staged change goes into 1 commit, 1 stays staged\n"
          "a absorbs them \xC2\xB7 x leaves one out or takes it in \xC2\xB7 Enter goes to it, or shows a commit\n"
          "\n"
          "A  Commit A  \xC2\xB7 pushed to origin/side already\n"
          "  g:2\n     1\n    -A\n    +a\n     3\n     4\n"
          "\n"
          "Stays staged\n"
          "  f:1  \xC2\xB7 its lines are of A and of older commits\n    -1\n    -A\n    +one\n    +a\n     3");
    check("where a change is", std::to_string(p.line_of_hunk(1)) + " " + std::to_string(p.line_of_hunk(0)), "4 12");
    check("it says that pushed commits change", h.plan.changes_pushed() ? "yes" : "no", "yes");
}

std::string joined(const std::vector<std::string>& v) {
    std::string s;
    for (const std::string& x : v) s += (s.empty() ? "" : " ") + x;
    return s;
}

std::string own(const std::string& refs) {
    std::string t = refs;
    for (char& c : t)
        if (c == '|') c = '\x1f';
    return joined(own_commits_only(parse_branch_refs(t)));
}

void own_commits() {
    check("a feature branch pushed: its own copy does not count",
          own("*|refs/heads/side|refs/remotes/origin/side|\n |refs/heads/main|refs/remotes/origin/main|\n |refs/remotes/origin/HEAD||refs/remotes/origin/main\n"
              " |refs/remotes/origin/main||\n |refs/remotes/origin/side||\n"),
          "--not --exclude=refs/remotes/origin/side --glob=refs/remotes refs/heads/main");
    check("on main: what is on the server is not its own", own("*|refs/heads/main|refs/remotes/origin/main|\n |refs/remotes/origin/main||\n"), "--not --glob=refs/remotes");
    check("a default branch of another name", own("*|refs/heads/trunk|refs/remotes/up/trunk|\n |refs/remotes/up/HEAD||refs/remotes/up/trunk\n |refs/remotes/up/trunk||\n"), "--not --glob=refs/remotes");
    check("one that follows main, pushed to a fork by its own name",
          own("*|refs/heads/a/b|refs/remotes/origin/main|\n |refs/remotes/origin/main||\n |refs/remotes/fork/a/b||\n"), "--not --exclude=refs/remotes/fork/a/b --glob=refs/remotes");
    check("no server", own("*|refs/heads/side||\n |refs/heads/master||\n"), "--not refs/heads/master");
    check("no server, on main", own("*|refs/heads/main||\n |refs/heads/side||\n"), "");
}

void output_read() {
    static constexpr char kRaw[] = "aaaa\0:100644 100755 1 2 M\0f\0:100644 100644 3 4 R090\0old\0new\0bbbb\0:000000 100644 0 5 A\0g h";
    const std::string z(kRaw, sizeof kRaw);
    std::string s;
    for (const auto& [c, l] : parse_raw_commits(z))
        for (const RawChange& r : l) s += c + " " + r.status + " " + r.from + ">" + r.path + " " + r.old_id + ">" + r.new_id + "; ";
    check("raw changes by commit", s, "aaaa M f>f 1>2; aaaa R old>new 3>4; bbbb A g h>g h 0>5; ");
    const GitObjects o = parse_objects("aa blob 4\na\nb\n\nbb missing\ncc blob 0\n\ndd blob 2\nhi\n");
    check("objects", std::to_string(o.size()) + " " + (o.contains("aa") ? *o.at("aa") : "") + (o.contains("dd") ? *o.at("dd") : ""), "3 a\nb\nhi");
    AbsorbCommit c;
    parse_commit_object("tree T\nparent P\nauthor A <a@x> 1 +0100\ncommitter C <c@x> 2 +0000\nencoding latin1\ngpgsig -----BEGIN\n tree X\n -----END\n\nSubject\n\ntree body\n", &c);
    check("a commit", c.tree + "|" + joined(c.parents) + "|" + c.author + "|" + c.encoding + "|" + c.message, "T|P|A <a@x> 1 +0100|latin1|Subject\n\ntree body\n");
}

}  // namespace

int main() {
    changes_followed();
    changes_in_place();
    page_shown();
    own_commits();
    output_read();
    if (failed) return std::printf("%d failed\n", failed), 1;
    std::printf("ok\n");
    return 0;
}

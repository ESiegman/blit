// Two versions of a branch compared commit by commit (rangediff.hpp).
#include "rangediff.hpp"

#include <algorithm>
#include <tuple>
#include <utility>

#include "gitabsorb.hpp"

namespace blit {

namespace {

std::string_view word(std::string_view* s) {
    while (!s->empty() && s->front() == ' ') s->remove_prefix(1);
    const std::string_view w = s->substr(0, s->find(' '));
    s->remove_prefix(w.size());
    return w;
}

// "3:" or "-:" (0) as a place; -1: neither.
int place_of(std::string_view w) {
    if (w.size() < 2 || w.back() != ':') return -1;
    w.remove_suffix(1);
    if (w.find_first_not_of('-') == std::string_view::npos) return 0;
    int n = 0;
    for (const char c : w) {
        if (c < '0' || c > '9' || n > 1'000'000) return -1;
        n = n * 10 + (c - '0');
    }
    return n;
}

std::string hash_of(std::string_view w) { return w.find_first_not_of('-') == std::string_view::npos ? std::string() : std::string(w); }

// "1:  4a5b6c = 1:  7d8e9f The subject"
bool commit_line(std::string_view s, RangeCommit* c) {
    c->old_n = place_of(word(&s));
    if (c->old_n < 0) return false;
    c->old_hash = hash_of(word(&s));
    const std::string_view k = word(&s);
    if (k.size() != 1) return false;
    switch (k[0]) {
        case '=': c->kind = RangeCommit::kSame; break;
        case '!': c->kind = RangeCommit::kChanged; break;
        case '<': c->kind = RangeCommit::kGone; break;
        case '>': c->kind = RangeCommit::kNew; break;
        default: return false;
    }
    c->new_n = place_of(word(&s));
    if (c->new_n < 0) return false;
    c->new_hash = hash_of(word(&s));
    if (!s.empty()) s.remove_prefix(1);
    c->subject = s;
    return !c->old_hash.empty() || !c->new_hash.empty();
}

std::string counted(size_t n, const char* one, const char* many) { return std::to_string(n) + " " + (n == 1 ? one : many); }

}  // namespace

std::vector<RangeCommit> parse_range_diff(std::string_view text) {
    std::vector<RangeCommit> out;
    while (!text.empty()) {
        const size_t nl = text.find('\n');
        const std::string_view line = text.substr(0, nl);
        text.remove_prefix(nl == std::string_view::npos ? text.size() : nl + 1);
        // (A patch's line is four spaces in, whatever it has after them.)
        if (line.starts_with("    ")) {
            if (!out.empty()) out.back().diff.emplace_back(line.substr(4));
            continue;
        }
        RangeCommit c;
        if (!commit_line(line, &c)) continue;
        c.open = c.kind == RangeCommit::kChanged;
        out.push_back(std::move(c));
    }
    return out;
}

bool range_unpaired(const std::vector<RangeCommit>& commits) {
    return std::ranges::any_of(commits, [&](const RangeCommit& a) {
        return a.kind == RangeCommit::kGone && std::ranges::any_of(commits, [&](const RangeCommit& b) { return b.kind == RangeCommit::kNew && b.subject == a.subject; });
    });
}

RangePage range_page(const RangeDiff& d) {
    RangePage p;
    auto add = [&](std::string_view s, u8 st) {
        if (s.empty()) return;
        if (p.style.empty() ? st != 0 : p.style.back() != st) p.off.push_back(static_cast<u32>(p.text.size())), p.style.push_back(st);
        p.text += s;
    };
    auto line = [&](int commit = -1) {
        add("\n", 0);
        p.lines.push_back(commit);
    };
    add(d.was, 3), add(" (" + d.was_at + ")", 4), add("  \xE2\x86\x92  ", 0), add(d.now, 3), add(" (" + d.now_at + ")", 4);
    if (!d.base.empty()) add("  \xC2\xB7 each since it left " + d.base, 4);
    line();
    size_t n[4] = {}, wide = 1, hash = 1;
    for (const RangeCommit& c : d.commits) {
        ++n[c.kind];
        wide = std::max(wide, std::to_string(std::max(c.old_n, c.new_n)).size());
        hash = std::max({hash, c.old_hash.size(), c.new_hash.size()});
    }
    if (d.commits.empty()) {
        add("Neither has a commit of its own", 0), line();
    } else {
        std::string s;
        const std::pair<RangeCommit::Kind, const char*> said[] = {
            {RangeCommit::kChanged, " changed"}, {RangeCommit::kNew, " new"}, {RangeCommit::kGone, " gone"}, {RangeCommit::kSame, " the same"}};
        for (const auto& [k, words] : said)
            if (n[k]) s += (s.empty() ? "" : ", ") + std::to_string(n[k]) + words;
        add(counted(d.commits.size(), "commit", "commits") + ": " + s, 0), line();
        add("Enter opens or closes a difference \xC2\xB7 s shows the commit", 4), line();
        add("The first sign is between the versions, the second the commit's own", 4), line();
    }
    line();
    auto cell = [&](int at, const std::string& h) {
        const std::string num = at ? std::to_string(at) : std::string("-");
        std::string s(wide - std::min(wide, num.size()), ' ');
        s += num + " " + (h.empty() ? std::string("-") : h);
        s.append(hash - std::min(hash, std::max<size_t>(h.size(), 1)), ' ');
        return s;
    };
    for (size_t i = 0; i < d.commits.size(); ++i) {
        const RangeCommit& c = d.commits[i];
        const int at = static_cast<int>(i);
        const char* mark = c.kind == RangeCommit::kSame ? "=" : c.kind == RangeCommit::kChanged ? "!" : c.kind == RangeCommit::kGone ? "-" : "+";
        const u8 st = c.kind == RangeCommit::kSame ? 4 : c.kind == RangeCommit::kChanged ? 3 : c.kind == RangeCommit::kGone ? 2 : 1;
        add(std::string(mark) + " ", st);
        add(cell(c.old_n, c.old_hash) + "  " + cell(c.new_n, c.new_hash) + "  ", 4);
        add(c.subject, c.kind == RangeCommit::kSame ? 4 : c.kind == RangeCommit::kGone ? 2 : 0);
        if (c.kind == RangeCommit::kChanged && !c.open) add("  \xE2\x80\xA6 " + counted(c.diff.size(), "line", "lines"), 4);
        line(at);
        if (!c.open) continue;
        for (const std::string& l : c.diff) {
            const char s = l.empty() ? ' ' : l[0];
            std::string_view v = l;
            while (!v.empty() && v.back() == '\r') v.remove_suffix(1);
            add("    " + std::string(v), l.starts_with("@@") ? 3 : s == '+' ? 1 : s == '-' ? 2 : 4), line(at);
        }
    }
    if (!p.text.empty()) p.text.pop_back();
    return p;
}

void range_typed(std::string_view typed, std::string* was, std::string* now) {
    while (!typed.empty() && typed.front() == ' ') typed.remove_prefix(1);
    while (!typed.empty() && typed.back() == ' ') typed.remove_suffix(1);
    size_t at = typed.find("..."), n = 3;
    if (at == std::string_view::npos) at = typed.find(".."), n = 2;
    if (at == std::string_view::npos) {  // (but not a space of "HEAD@{2 days ago}")
        n = 1;
        for (size_t i = 0, in = 0; i < typed.size() && at == std::string_view::npos; ++i) {
            if (typed[i] == '{') ++in;
            else if (typed[i] == '}' && in) --in;
            else if (typed[i] == ' ' && !in) at = i;
        }
    }
    *was = typed.substr(0, at);
    *now = at == std::string_view::npos ? std::string_view{} : typed.substr(at + n);
    while (!now->empty() && now->front() == ' ') now->erase(0, 1);
    if (now->empty()) *now = "HEAD";
    if (was->empty()) *was = "HEAD";
}

bool range_read(const GitCaller& git, const std::string& was, const std::string& now, RangeDiff* out, std::string* why) {
    *out = {};
    out->was = was, out->now = now;
    auto line = [&](const std::vector<std::string>& args, std::string* said) {
        const GitRan r = git(args, {}, {});
        *said = r.out.substr(0, r.out.find('\n'));
        return r.code == 0 && !said->empty();
    };
    std::string a, b, base;
    for (const auto& [name, full, at] : {std::tuple{&was, &a, &out->was_at}, std::tuple{&now, &b, &out->now_at}}) {
        if (!line({"rev-parse", "-q", "--verify", *name + "^{commit}"}, full)) return *why = "No commit is called " + *name, false;
        if (!line({"rev-parse", "--short", *full}, at)) *at = full->substr(0, 10);
    }
    const GitRan r = git({"for-each-ref", kBranchRefsFormat, "refs/heads", "refs/remotes"}, {}, {});
    const BranchRefs refs = parse_branch_refs(r.out);
    if (now == "HEAD" && !refs.current.empty()) out->now = refs.current;
    // The branch both left: one that has neither whole (there would be
    // nothing to compare on that side); a server's before main here.
    std::string from;
    for (const std::string& t : refs.trunk) {
        std::string old_left, new_left;
        if (!line({"rev-list", "--count", t + ".." + a}, &old_left) || !line({"rev-list", "--count", t + ".." + b}, &new_left)) continue;
        if (old_left == "0" || new_left == "0") continue;
        from = t;
        break;
    }
    std::vector<std::string> args = {"range-diff", "--no-color"};
    if (from.empty()) {
        args.push_back(a + "..." + b);
    } else {
        args.push_back(from + ".." + a), args.push_back(from + ".." + b);
        out->base = from.starts_with("refs/remotes/") ? from.substr(13) : from.substr(11);
    }
    const GitRan d = git(args, {}, {});
    if (d.code != 0) return *why = "git range-diff: " + d.err.substr(0, d.err.find('\n')), false;
    out->commits = parse_range_diff(d.out);
    // (Git pairs two patches that differ by less than 60% of their size, and
    // a commit of a line or two is over that with one word changed.)
    if (range_unpaired(out->commits)) {
        args.insert(args.begin() + 1, "--creation-factor=95");
        if (const GitRan more = git(args, {}, {}); more.code == 0) out->commits = parse_range_diff(more.out);
    }
    return true;
}

}  // namespace blit

// The one list that every Git question for a commit, a branch or a tag asks
// with (revisions.hpp has its rows): beside them, the message and the files
// of the one the choice is on. They are read on git's thread, one at a time:
// held arrows never queue, and what comes late for a row the choice has left
// is kept but not shown.
#include "apprevision.hpp"

#include <algorithm>
#include <map>

#include "findbox.hpp"
#include "fuzzy.hpp"
#include "inputaccess.hpp"
#include "vcs.hpp"

namespace blit {

namespace {
constexpr const char* kTypeOne = "Type a revision";
}

struct RevisionChooser::Box {
    RevisionAsk ask;
    RevisionList list;
    bool jj = false;
    std::string note;                         // the footer's, while nothing is typed that changes it
    std::string on;                           // the revision the preview is to show ("": none)
    std::string about;                        // what it says where there is none
    bool looking = false;                     // git is being asked of one
    std::map<std::string, ListPreview> seen;  // what it has said
};

void RevisionChooser::open(RevisionAsk ask, const RevisionsKnown& known, const std::string& root, const std::string& narrowed) {
    if (root != root_) used_.clear(), root_ = root;
    auto box = std::make_shared<Box>();
    box->list = revision_rows(known, ask.wants, used_);
    box->jj = known.jj && !ask.wants.for_git;
    if (box->list.rows.empty() && ask.others.empty() && !ask.none.empty()) return status_.notify(ask.none);
    if (ask.wants.commits && !narrowed.empty()) box->note = "The commits are those History shows: " + narrowed;
    else if (!box->list.left.empty() && ask.typed) box->note = std::to_string(box->list.left.size()) + " more: type the whole name";
    else box->note = ask.note;
    box->ask = std::move(ask);
    std::vector<std::string> rows;
    for (const RevisionAsk::Other& o : box->ask.others) rows.push_back(o.row);
    const size_t others = rows.size();
    for (const Revision& r : box->list.rows) rows.push_back(r.row);
    const auto at = std::ranges::find(box->list.rows, box->ask.start, &Revision::rev);
    const size_t start = at == box->list.rows.end() ? 0 : others + static_cast<size_t>(at - box->list.rows.begin());
    const auto other_at = [box, others](int i) { return i >= 0 && static_cast<size_t>(i) < others ? &box->ask.others[static_cast<size_t>(i)] : nullptr; };
    const auto rev_at = [box, others, other_at](int i) {
        if (const RevisionAsk::Other* const o = other_at(i)) return o->rev;
        const size_t n = i < 0 ? ~size_t{0} : static_cast<size_t>(i) - others;
        return n < box->list.rows.size() ? box->list.rows[n].rev : std::string();
    };
    const auto moved = [this, box, other_at, rev_at](int i) {
        const RevisionAsk::Other* const o = other_at(i);
        show(box, rev_at(i), o ? o->about : std::string());
    };
    status_.find_preview_item(
        box->ask.prompt, std::move(rows), start, moved,
        [this, box, other_at, rev_at](int i) {
            if (other_at(i)) return box_.reset(), box->ask.chose_other(static_cast<size_t>(i));
            if (const std::string rev = rev_at(i); !rev.empty()) answer(box, rev, false);
        },
        [this, box] {
            if (box_ == box) box_.reset();
        });
    box_ = box;
    if (box->ask.typed)
        status_.choose_typed([this, box](const std::string& typed) -> std::string {
            if (box->ask.reads && !box->ask.reads(typed).empty()) return box_.reset(), box->ask.chose_typed(typed), std::string();
            std::string why;
            const std::string rev = revision_read(typed, &why);
            if (rev.empty()) box_.reset();
            if (!rev.empty()) answer(box, rev, true);
            return why;
        });
    status_.find_preview_own();
    FindBox& f = input_.find_state();
    f.pv_tall = true;
    if (box->list.rows.empty() && !others) f.waiting = kTypeOne;
    if (!box->note.empty()) status_.find_ask_footer(box->note);
    f.filter_by = [this, box](const std::string& typed) { return filter(box, typed); };  // (set here: find_filter_by would go back to the first row)
    moved(static_cast<int>(start));
}

// What is typed has changed: what the rows are matched with. Typed whole
// (HEAD~3), or in no row, it is the revision itself: no row stands before it,
// and the preview is its own.
std::string RevisionChooser::filter(const std::shared_ptr<Box>& box, const std::string& typed) {
    box_ = box;  // (the list again, after an answer that would not do)
    FindBox& f = input_.find_state();
    f.moved_at = -1;  // (the row that is first now is shown, if it is the one shown before too)
    f.waiting = box->list.rows.empty() && box->ask.others.empty() && typed.empty() ? kTypeOne : "";
    if (const std::string does = box->ask.reads && !typed.empty() ? box->ask.reads(typed) : std::string(); !does.empty()) {
        f.waiting = does;
        show(box, {});
        return "\x01";  // (in no row)
    }
    const std::string rev = revision_read(typed, nullptr);
    bool itself = box->ask.typed && !rev.empty() && revision_whole(rev, box->list, box->jj);
    if (!itself && !rev.empty()) {
        const std::vector<FuzzyTerm> terms = fuzzy_terms(typed);
        const auto has = [&](const std::string& row) { return std::ranges::all_of(terms, [&](const FuzzyTerm& t) { return fuzzy_score(t, row) >= 0; }); };
        itself = std::ranges::none_of(box->list.rows, has, &Revision::row) && std::ranges::none_of(box->ask.others, has, &RevisionAsk::Other::row);
    }
    if (!itself) return typed;
    if (!box->ask.typed) {  // (no row, and nothing else is an answer)
        show(box, {});
        return typed;
    }
    f.waiting = "Enter takes " + rev + " as it is typed";
    show(box, rev);
    return "\x01";  // (in no row)
}

void RevisionChooser::show(const std::shared_ptr<Box>& box, const std::string& rev, const std::string& about) {
    box->on = rev, box->about = about;
    give(*box);
    look(box);
}

void RevisionChooser::give(const Box& box) {
    if (const FindBox& f = input_.find_state(); f.mode != FindBox::kFindPick || !f.pv_own) return;  // (a question of ssh's is over it)
    if (const auto it = box.seen.find(box.on); it != box.seen.end()) return status_.find_preview_given(it->second);
    ListPreview p;
    p.note = box.about;
    if (!box.on.empty()) p.note = "Reading " + vcs_short(box.on) + "\xE2\x80\xA6";
    status_.find_preview_given(std::move(p));
}

// The revision the choice is on asked of git, unless it has been, or another
// is being read: then once that has come.
void RevisionChooser::look(const std::shared_ptr<Box>& box) {
    if (box->looking || box->on.empty() || box->seen.contains(box->on)) return;
    box->looking = true;
    repo_.git_steps(
        [words = (box->jj ? repo_.git_vcs() : vcs_of(VcsKind::kGit)).brief(box->on)](const GitCaller& git, std::string* said) {
            const GitRan r = git(words, {}, {});
            *said = r.code == 0 ? revision_preview(r.out) : std::string();
            return !said->empty();
        },
        {}, false, [this, box, rev = box->on](bool ok, std::string text) {
            box->looking = false;
            if (box_ != box) return;  // (shut, or another question's)
            ListPreview p;
            if (ok) p.path = vcs_short(rev), p.text = std::move(text), p.given = true;
            else p.note = "No revision " + vcs_short(rev) + " here";
            box->seen[rev] = std::move(p);
            if (box->on == rev) give(*box);
            look(box);
        });
}

void RevisionChooser::answer(const std::shared_ptr<Box>& box, const std::string& rev, bool typed) {
    box_.reset();
    if (!typed) {
        std::erase(used_, rev);
        used_.insert(used_.begin(), rev);
        if (used_.size() > kRevisionsUsed) used_.pop_back();
    }
    if (!box->ask.hash || is_object_id(rev)) return box->ask.chose(rev);
    // (jj's own words in a Jujutsu repository, for git's hash.)
    std::vector<std::string> args = box->jj ? std::vector<std::string>{"jj", "log", "--no-graph", "-n", "1", "-T", "commit_id", "-r", rev}
                                            : std::vector<std::string>{"rev-parse", "--verify", "--quiet", rev + "^{commit}"};
    repo_.git_ask(std::move(args), "Find " + rev, [box, rev, refuse = status_.ask_again()](bool ok, const std::string& said) {
        const std::string hash = said.substr(0, std::min(said.find_first_of(" \r\n"), said.size()));
        if (!ok || !is_object_id(hash)) return refuse("There is no revision \"" + rev + "\" here");
        box->ask.chose(hash);
    });
}

}  // namespace blit

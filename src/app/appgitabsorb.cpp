// "Git: Absorb staged fixes into their commits": the Absorb tab, each
// staged change under the commit of the branch it belongs to, and those that
// are unclear, which stay staged (gitabsorb.hpp works both out). x leaves a
// change out or takes it in again, a writes the commits again with them.
// "Git: Undo the last git action" takes that back, the changes staged again.
#include "appgitabsorb.hpp"

#include <algorithm>
#include <memory>
#include <utility>

#include "doc.hpp"
#include "git.hpp"
#include "gitabsorb.hpp"
#include "look.hpp"

namespace blit {

struct GitAbsorbFeature::Ui {
    u64 doc = 0;
    std::string root;
    std::shared_ptr<AbsorbPlan> plan;
    AbsorbPage page;
    u64 asked = 0;     // (the last reading asked for: an older one's answer is dropped)
    bool busy = false;  // the commits are being written
};

void GitAbsorbFeature::show() {
    const GitStatus* st = repo_.git_status_known();
    if (!st) return status_.notify("Not in a git repository");
    if (st->kind == VcsKind::kJj) return status_.notify("Jujutsu stages nothing: jj absorb moves what is changed into the changes it belongs to");
    if (st->rebasing || st->merging || st->picking) return status_.notify("A rebase, merge or cherry-pick is under way: finish or abort it first");
    if (!ui_) ui_ = std::make_shared<Ui>();
    if (ui_->busy) return status_.notify("The commits are being written");
    auto plan = std::make_shared<AbsorbPlan>();
    repo_.git_steps([plan](const GitCaller& git, std::string* why) { return absorb_read(git, plan.get(), why); }, "Absorb", false,
                    [this, plan, n = ++ui_->asked, root = st->root](bool ok, const std::string& why) {
                        if (n != ui_->asked) return;
                        if (!ok) return status_.notify(why);
                        ui_->plan = plan;
                        ui_->root = root;
                        if (Doc* d = panels_.view_open(&ui_->doc, "Absorb")) {
                            d->style_bits[1] = kInkAdded << kCellInkShift;
                            d->style_bits[2] = kInkDiagnostic << kCellInkShift;
                        }
                        fill(-1);
                        // (The cursor on the first change shown.)
                        const auto first = std::ranges::find_if(ui_->page.lines, [](const AbsorbPage::Line& l) { return l.hunk >= 0; });
                        if (first != ui_->page.lines.end()) fill(first->hunk);
                    });
}

// The tab drawn again, the cursor on that change (-1: where it was).
void GitAbsorbFeature::fill(int hunk) {
    ui_->page = absorb_page(*ui_->plan);
    const AbsorbPage& p = ui_->page;
    panels_.view_fill(ui_->doc, p.text, p.off, p.style, hunk < 0 ? -1 : p.line_of_hunk(hunk), 0);
}

bool GitAbsorbFeature::key(const SDL_KeyboardEvent& k) {
    if (!ui_ || !ui_->doc || !ui_->plan || !panels_.tab_in_front(ui_->doc)) return false;
    if (k.mod & (SDL_KMOD_CTRL | SDL_KMOD_ALT | SDL_KMOD_GUI | SDL_KMOD_SHIFT)) return false;
    if (!panels_.view_keys()) return false;
    const bool enter = k.key == SDLK_RETURN || k.key == SDLK_KP_ENTER;
    if (!enter && k.key != SDLK_A && k.key != SDLK_X) return false;
    panels_.key_taken();
    if (ui_->busy) return true;
    if (k.key == SDLK_A) return apply(), true;
    const u64 at = docs_.front_cursor_line();
    const AbsorbPage::Line ln = at < ui_->page.lines.size() ? ui_->page.lines[at] : AbsorbPage::Line{};
    if (ln.hunk < 0) {
        if (enter && ln.commit >= 0) {
            const AbsorbCommit& c = ui_->plan->commits[static_cast<size_t>(ln.commit)];
            repo_.git_open_text({"show", "--stat", "--patch", "--no-ext-diff", c.full}, c.hash);
        } else if (!enter) {
            status_.notify("Put the cursor on a change to leave it out");
        }
        return true;
    }
    AbsorbHunk& h = ui_->plan->hunks[static_cast<size_t>(ln.hunk)];
    if (enter) {
        docs_.open_place(ui_->root + "/" + h.path, h.new_line + 1, 0);
    } else if (h.commit < 0) {
        status_.notify("It stays staged: " + h.why);
    } else {
        h.left_out = !h.left_out;
        fill(ln.hunk);
    }
    return true;
}

void GitAbsorbFeature::apply() {
    const AbsorbPlan& plan = *ui_->plan;
    if (!plan.taken()) return status_.notify("No staged change to put into a commit");
    if (plan.changes_pushed() &&
        !status_.confirm("Commits already pushed to " + plan.server + " are written again. Pushing the branch then needs a force push. Go on?", "Absorb"))
        return;
    repo_.git_checked(true, "Not absorbed", [this] { apply_checked(); });
}

void GitAbsorbFeature::apply_checked() {
    if (!ui_ || !ui_->plan || ui_->busy) return;  // (closed or begun since)
    const AbsorbPlan& plan = *ui_->plan;
    ui_->busy = true;
    struct Went {
        AbsorbPlan plan;
        bool moved = false;
    };
    auto went = std::make_shared<Went>(Went{plan, false});
    const size_t stay = plan.hunks.size() - plan.taken();
    repo_.git_steps([went](const GitCaller& git, std::string* said) { return absorb_apply(git, went->plan, &went->moved, said); }, "Absorb", true,
                    [this, went, stay](bool ok, const std::string& said) {
                        ui_->busy = false;
                        if (went->moved) {
                            status_.notify("The branch or what is staged has changed: look at the changes again, then absorb them", 1);
                            return show();
                        }
                        if (!ok) return status_.notify("Not absorbed: " + said, 1);
                        docs_.close_tab(std::exchange(ui_->doc, 0));
                        ui_->plan.reset();
                        status_.notify(said + (stay ? ", " + std::to_string(stay) + (stay == 1 ? " stays staged" : " stay staged") : ""));
                    });
}

std::string GitAbsorbFeature::dump() {
    if (!ui_ || !ui_->doc || !panels_.tab_open(ui_->doc)) return "no absorb tab";
    std::string out = panels_.tab_text(ui_->doc);
    std::ranges::replace(out, '\n', '|');
    return out;
}

}  // namespace blit

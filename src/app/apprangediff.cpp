// "Git: Compare two versions of the branch, commit by commit": the branch
// checked out against what it was: its copy on the server, a place its reflog
// has (before a rebase, an amend), another branch, or any two versions typed.
// git range-diff pairs the commits (rangediff.hpp); the Versions tab lists
// them, a changed one with how its patch differs.
#include "apprangediff.hpp"

#include <algorithm>
#include <memory>
#include <set>
#include <utility>
#include <vector>

#include "doc.hpp"
#include "git.hpp"
#include "look.hpp"
#include "rangediff.hpp"

namespace blit {

struct RangeDiffFeature::Ui {
    u64 doc = 0;
    RangeDiff diff;
    std::vector<int> lines;
    u64 asked = 0;  // (the last comparison asked for: an older one's answer is dropped)
};

void RangeDiffFeature::pick() {
    const GitStatus* st = repo_.git_status_known();
    if (!st) return status_.notify("Not in a git repository");
    if (st->head_full.empty()) return status_.notify("There is no commit yet to compare");
    const std::string branch = st->branch.empty() ? "HEAD" : st->branch;
    repo_.git_ask({"reflog", "show", "-n", "100", "--date=relative", "--format=%H%x1f%h%x1f%gd%x1f%gs", branch, "--"}, "Versions", [this, branch](bool ok, const std::string& text) {
        const GitStatus* now = repo_.git_status_known();
        if (!now) return;
        struct Version {
            std::string rev, said;
        };
        std::vector<Version> versions;
        std::vector<std::string> rows;
        auto add = [&](const std::string& rev, const std::string& said, const std::string& row) {
            versions.push_back({rev, said});
            rows.push_back(row);
        };
        if (!now->upstream.empty() && now->compared) add(now->upstream, now->upstream, now->upstream + "  \xC2\xB7 the branch it follows");
        std::set<std::string> seen = {now->head_full};
        if (ok)
            for (const GitReflog& e : parse_reflog(text)) {
                if (!seen.insert(e.full).second) continue;
                std::string when = e.when;  // ("side@{3 days ago}")
                if (const size_t b = when.find("@{"); b != std::string::npos && when.back() == '}') when = when.substr(b + 2, when.size() - b - 3);
                add(e.full, branch + " at " + e.hash, e.hash + "  after " + e.what + "  \xC2\xB7 " + when);
            }
        for (const bool remote : {false, true})
            for (const GitBranch& b : *repo_.git_branches_known())
                if (!b.current && b.remote == remote && b.name != now->upstream) add(b.name, b.name, b.name + "  \xC2\xB7 " + (remote ? "remote branch" : "branch"));
        auto typed = [this](const std::string& s) {
            if (s.find_first_not_of(' ') == std::string::npos) return;
            std::string was, to;
            range_typed(s, &was, &to);
            compare(was, to, was);
        };
        if (rows.empty()) return status_.ask("Compare with, or OLD..NEW", {}, typed);
        status_.choose("Compare with, or OLD..NEW", std::move(rows), [this, versions](int i) {
            if (i >= 0 && static_cast<size_t>(i) < versions.size()) compare(versions[static_cast<size_t>(i)].rev, "HEAD", versions[static_cast<size_t>(i)].said);
        });
        status_.choose_typed(typed);
    });
}

void RangeDiffFeature::compare(const std::string& was, const std::string& now, const std::string& said) {
    if (!ui_) ui_ = std::make_shared<Ui>();
    auto d = std::make_shared<RangeDiff>();
    repo_.git_steps([d, was, now](const GitCaller& git, std::string* why) { return range_read(git, was, now, d.get(), why); }, "Compare versions", false,
                    [this, d, said, n = ++ui_->asked](bool ok, const std::string& why) {
                        if (n != ui_->asked) return;
                        if (!ok) return status_.notify(why, 1);
                        ui_->diff = std::move(*d);
                        ui_->diff.was = said;
                        if (Doc* t = panels_.view_open(&ui_->doc, "Versions")) {
                            t->style_bits[1] = kInkAdded << kCellInkShift;
                            t->style_bits[2] = kInkDiagnostic << kCellInkShift;
                        }
                        fill(0);
                    });
}

void RangeDiffFeature::fill(i64 line) {
    RangePage p = range_page(ui_->diff);
    ui_->lines = std::move(p.lines);
    panels_.view_fill(ui_->doc, std::move(p.text), std::move(p.off), std::move(p.style), line, 0);
}

bool RangeDiffFeature::key(const SDL_KeyboardEvent& k) {
    if (!ui_ || !ui_->doc || !panels_.tab_in_front(ui_->doc)) return false;
    if (k.mod & (SDL_KMOD_CTRL | SDL_KMOD_ALT | SDL_KMOD_GUI | SDL_KMOD_SHIFT)) return false;
    if (!panels_.view_keys()) return false;
    const bool enter = k.key == SDLK_RETURN || k.key == SDLK_KP_ENTER;
    if (!enter && k.key != SDLK_S) return false;
    panels_.key_taken();
    const u64 at = docs_.front_cursor_line();
    if (at >= ui_->lines.size() || ui_->lines[at] < 0) return true;
    const int i = ui_->lines[at];
    RangeCommit& c = ui_->diff.commits[static_cast<size_t>(i)];
    if (enter && c.kind == RangeCommit::kChanged) {
        c.open = !c.open;
        // (The cursor on the commit's own line, which its difference is under.)
        fill(std::ranges::find(ui_->lines, i) - ui_->lines.begin());
        return true;
    }
    const std::string& hash = c.new_hash.empty() ? c.old_hash : c.new_hash;
    repo_.git_open_text({"show", "--stat", "--patch", "--no-ext-diff", hash}, hash);
    return true;
}

std::string RangeDiffFeature::dump() {
    if (!ui_ || !ui_->doc || !panels_.tab_open(ui_->doc)) return "no versions tab";
    std::string out = panels_.tab_text(ui_->doc);
    std::ranges::replace(out, '\n', '|');
    return out;
}

}  // namespace blit

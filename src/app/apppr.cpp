// Pull requests, asked of the server origin is on (forgeserver.hpp: GitHub
// through gh, a Gitea or a Forgejo over its API): the open ones listed, and
// those closed and merged; one checked out, its changes shown, the comments on its lines listed (each gone to, and
// answered) and shown after those lines in the files; one approved, sent
// back for changes, commented on or merged; and one made of the branch
// checked out, which is pushed first where it has to be. Each runs in the background;
// what posts to the server asks first.
#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <functional>

#include <SDL3/SDL.h>
#include <map>
#include <memory>
#include <utility>

#include "apppr.hpp"
#include "doc.hpp"
#include "encoding.hpp"
#include "frame.hpp"
#include "forgeserver.hpp"
#include "forgetab.hpp"
#include "fsio.hpp"
#include "git.hpp"
#include "gitpanel.hpp"
#include "gitrun.hpp"
#include "look.hpp"
#include "netlog.hpp"
#include "remote.hpp"
#include "textbox.hpp"
#include "vcs.hpp"

namespace blit {

struct PrUi {
    std::vector<PrInfo> last;        // the last ones listed
    std::string listed;              // (their repository)
    i64 number = 0;                  // the one the comments are of
    std::string root;                // (and its repository)
    // The pending reviews' line comments, each kept until it is sent: by the
    // repository and the pull request.
    std::map<std::pair<std::string, i64>, std::vector<PrComment>> pending;
    std::string unsaid;  // (what was typed for a line that turned out not to be the pull request's: offered at the next)
    // What was typed for a pull request not made yet, by the repository and
    // the branch: offered again until it is made.
    struct Draft {
        std::string title, body;
    };
    std::map<std::pair<std::string, std::string>, Draft> drafts;
    std::vector<PrComment> comments;
    // The notes after the commented lines on show, for each view.
    struct Notes {
        u64 key[5] = {};
        std::vector<GridNote> notes;
        std::vector<std::vector<u32>> cells;
    } views[kMaxViews];
    std::vector<GridNote> merged[kMaxViews];
};

PrFeature::PrFeature(BufferAccess& docs, PanelHost& panels, Status& status, Workspace& workspace, GitAccess& repo, ForgeAccess& forge, LspAccess& code,
                     ScriptAccess& scripts, FrameAccess& frame, InputAccess& input, SessionAccess& session)
    : docs_(docs), panels_(panels), status_(status), workspace_(workspace), repo_(repo), forge_(forge), scripts_(scripts),
      frame_(frame), input_(input), session_(session), tabs_(std::make_shared<ForgeTabs>(docs, panels, code, "PR")) {}

ForgeServer& PrFeature::server() { return forge_.forge_server(); }

// What went wrong, said: whether anything did.
bool PrFeature::failed(const ForgeFault& f) {
    if (!f.ok()) status_.notify(f.why, f.level);
    return !f.ok();
}

// "Git: Pull requests…": the open ones, then a row for the closed and merged
// ones, which lists those; then what to do with the one chosen.
void PrFeature::list(bool closed) {
    if (forge_.gitlab_origin()) return forge_.gitlab_mrs();  // (GitLab's merge requests: through glab, appgitlab.cpp)
    if (!forge_.forge_served("Pull requests")) return;
    if (!pr_) pr_ = std::make_shared<PrUi>();
    server().pr_list(closed, [this, closed, root = workspace_.git_root()](const ForgeFault& f, const std::vector<PrInfo>& all) {
        if (failed(f) || workspace_.git_root() != root) return;
        pr_->last = all;
        pr_->listed = root;
        static constexpr const char* kClosed = "Closed and merged pull requests";
        if (all.empty() && closed) return status_.notify("No closed or merged pull requests");
        if (all.empty()) return status_.notify_act("No open pull requests", 0, std::string(kClosed) + "\xE2\x80\xA6", [this] { list(true); });
        std::vector<std::string> rows;
        for (const PrInfo& i : all) {
            const std::string state = i.over() ? i.state : i.draft ? "draft" : i.decision == "APPROVED" ? "approved" : i.decision == "CHANGES_REQUESTED" ? "changes asked for" : "";
            rows.push_back("#" + std::to_string(i.number) + "  " + i.title + "  \xC2\xB7 " + i.author + ", " + i.branch + (state.empty() ? "" : "  \xC2\xB7 " + state));
        }
        if (!closed) rows.push_back(std::string(kClosed) + "\xE2\x80\xA6");
        status_.choose(closed ? kClosed : "Pull requests", std::move(rows), [this, all](int k) {
            if (k < 0) return;
            if (static_cast<size_t>(k) < all.size()) menu(all[static_cast<size_t>(k)]);
            else list(true);
        });
    });
}

// "Git: Open a pull request by number…": its tab, whether it is open or not.
void PrFeature::open_number() {
    if (forge_.gitlab_origin()) return status_.notify("A merge request is not opened by its number in blit: \"Git: Pull requests\xE2\x80\xA6\" lists GitLab's open ones", 1);
    if (!forge_.forge_served("Pull requests")) return;
    status_.ask("The pull request's number", {}, [this](const std::string& typed) -> std::string {
        if (typed.empty()) return {};
        if (const i64 n = issue_number(typed)) return tab(n), std::string();
        return "Not a pull request's number: " + typed;
    });
}

// What can be done with one: no verdict on one that is closed or merged, and no merge.
void PrFeature::menu(const PrInfo& pr) {
    const i64 n = pr.number;
    const std::string tag = "#" + std::to_string(n), url = pr.url;
    std::vector<std::string> rows;
    std::vector<std::function<void()>> acts;
    const auto add = [&](std::string row, std::function<void()> act) { rows.push_back(std::move(row)), acts.push_back(std::move(act)); };
    add("Check out " + tag, [this, n] { checkout(n); });
    add("Show the changes of " + tag, [this, n] { changes(n); });
    add("The comments on its lines", [this, n] { comments(n, true); });
    if (!pr.over()) {
        add("Approve " + tag, [this, n] { review(n, "approve"); });
        add("Ask for changes to " + tag + "\xE2\x80\xA6", [this, n] { review(n, "request-changes"); });
    }
    add("Comment on " + tag + "\xE2\x80\xA6", [this, n] { review(n, "comment"); });
    if (!pr.over()) add("Merge " + tag + "\xE2\x80\xA6", [this, n] { merge(n); });
    add("Open " + tag + " in a tab", [this, n] { tab(n); });
    if (!url.empty()) add("Open " + tag + " in the browser", [this, url] { panels_.open_link_outside(url); });
    status_.choose("Pull request " + tag, std::move(rows), [acts = std::move(acts)](int k) {
        if (k >= 0 && static_cast<size_t>(k) < acts.size()) acts[static_cast<size_t>(k)]();
    });
}

// Checked out, and its comments asked for: they show after their lines in
// the files from then on.
void PrFeature::checkout(i64 n) {
    server().pr_checkout(n, [this, n](const ForgeFault& f) {
        if (failed(f)) return;
        repo_.git_switch_mark();  // (its branch's working set back without asking: it was checked out here)
        repo_.git_refresh();
        session_.reload_changed();  // (the files are the pull request's now)
        status_.notify("Checked out #" + std::to_string(n));
        comments(n, false);
    });
}

// Its changes, as the server gives them, in a tab of their own, coloured as a diff.
void PrFeature::changes(i64 n) {
    server().pr_diff(n, [this, n](const ForgeFault& f, const std::string& out) {
        if (failed(f)) return;
        std::string text = out;
        std::vector<u32> off;
        std::vector<u8> style;
        diff_colours(text, &off, &style);
        if (text.empty()) text = "(no changes)", off = {0}, style = {4};
        Doc* d = docs_.new_doc();
        d->title = "#" + std::to_string(n) + " (changes)";
        d->read_only = true;
        panels_.view_fill(d->id, std::move(text), std::move(off), std::move(style), 0, 0);
        docs_.show_doc(d->id);
        frame_.theme_pick();
    });
}

// The comments on its lines (as threads: each answer under what it
// answers), asked for; listed, if `show`: Enter goes to the line, and the
// comment can be answered from there.
void PrFeature::comments(i64 n, bool show) {
    if (!pr_) pr_ = std::make_shared<PrUi>();
    server().pr_comments(n, [this, n, show](const ForgeFault& f, const std::vector<PrComment>& all) {
        if (failed(f)) return;
        PrUi& u = *pr_;
        u.number = n;
        u.root = workspace_.git_root();
        u.comments = all;
        for (PrUi::Notes& v : u.views) v.key[0] = ~0ull;
        status_.redraw();
        if (!show) return;
        if (u.comments.empty()) return status_.notify("No comments on the lines of #" + std::to_string(n));
        // Threads: each first comment, then its answers.
        std::vector<size_t> order;
        for (size_t i = 0; i < u.comments.size(); ++i) {
            if (u.comments[i].reply_to) continue;
            order.push_back(i);
            for (size_t j = 0; j < u.comments.size(); ++j)
                if (u.comments[j].reply_to == u.comments[i].id) order.push_back(j);
        }
        std::vector<std::string> rows;
        std::vector<PrComment> listed;
        for (const size_t i : order) {
            const PrComment& c = u.comments[i];
            listed.push_back(c);
            rows.push_back((c.reply_to ? "    " : "") + c.path + (c.taken_out ? " (taken out)" : c.line ? ":" + std::to_string(c.line) : " (changed since)") + "  " + c.author + ": " + gitui::first_line(c.body));
        }
        status_.choose("Comments on #" + std::to_string(n), std::move(rows), [this, n, listed = std::move(listed)](int k) {
            if (k >= 0 && static_cast<size_t>(k) < listed.size()) comment_menu(n, listed[static_cast<size_t>(k)]);
        });
    });
}

// A comment chosen: gone to (its file, at its line; one on a line taken
// out, the file), or answered: on the pull request `n` it is of, whichever
// one's comments have been asked for since.
void PrFeature::comment_menu(i64 n, const PrComment& c) {
    const i64 line = c.taken_out ? 0 : c.line;
    status_.choose(c.author + ": " + gitui::first_line(c.body), {"Go to " + c.path + (line ? ":" + std::to_string(line) : ""), "Answer\xE2\x80\xA6"}, [this, n, c, line](int k) {
        if (k == 0) {
            input_.remember_place();
            if (!docs_.open_file((workspace_.git_root() + "/" + c.path).c_str())) return;
            if (line > 0) {
                Editor& ed = docs_.front_doc()->ed;
                ed.move_to(ed.buf.line_start(std::min<u64>(static_cast<u64>(line - 1), ed.buf.line_count() - 1)), false);
                docs_.cursor_shown();
            }
        } else if (k == 1) {
            status_.ask("Answer " + c.author, {}, [this, n, c](const std::string& text) {
                if (text.empty() || !status_.confirm("Post this answer on " + server().name() + "?\n\n" + text, "Post")) return;
                server().pr_answer(n, c, text, [this, n](const ForgeFault& f) {
                    if (failed(f)) return;
                    status_.notify("Answered");
                    comments(n, false);
                });
            });
        }
    });
}

// Approved, sent back for changes, or commented on (the text asked for, but
// for approving); asked first, for it is posted.
void PrFeature::review(i64 n, const std::string& kind) {
    auto send = [this, n, kind](const std::string& text) {
        const std::string tag = "#" + std::to_string(n), on = " on " + server().name() + "?";
        const std::string what = (kind == "approve" ? "Approve " + tag : kind == "request-changes" ? "Ask for changes to " + tag : "Post this comment on " + tag) + on;
        if (!status_.confirm(what + (text.empty() ? std::string() : "\n\n" + text), kind == "approve" ? "Approve" : "Post")) return;
        const PrVerdict verdict = kind == "approve" ? PrVerdict::kApprove : kind == "request-changes" ? PrVerdict::kRequestChanges : PrVerdict::kComment;
        server().pr_review(n, verdict, text, {}, [this, kind, n](const ForgeFault& f) {
            if (failed(f)) return;
            status_.notify(kind == "approve" ? "Approved #" + std::to_string(n) : kind == "request-changes" ? "Asked for changes to #" + std::to_string(n) : "Commented on #" + std::to_string(n));
        });
    };
    if (kind == "approve") return send({});
    status_.ask(kind == "request-changes" ? "What should change" : "Comment", {}, [send](const std::string& text) {
        if (!text.empty()) send(text);
    });
}

// Merged, the way chosen; asked first. Its tab then says so.
void PrFeature::merge(i64 n) {
    const std::string tag = "#" + std::to_string(n);
    status_.choose("Merge " + tag, {"Merge commit", "Squash and merge", "Rebase and merge"}, [this, n, tag](int k) {
        if (k < 0 || k > 2) return;
        if (!status_.confirm("Merge " + tag + " on " + server().name() + " (" + std::string(k == 0 ? "a merge commit" : k == 1 ? "squashed" : "rebased") + ")?", "Merge")) return;
        server().pr_merge(n, k == 0 ? PrMerge::kMerge : k == 1 ? PrMerge::kSquash : PrMerge::kRebase, [this, n](const ForgeFault& f) {
            if (!failed(f)) tab(n);
        });
    });
}

// The comments of the pull request whose comments were asked for, after
// their lines in the files on show (those of the repository). One on a
// line the pull request takes out is not: its line is the base's, and
// the file has no such line to put it after.
void PrFeature::marks(FrameDesc& fd, Font& font) {
    if (!pr_ || pr_->comments.empty()) return;
    PrUi& u = *pr_;
    const std::string root = workspace_.git_root();
    if (root.empty()) return;
    for (u32 vi = 0; vi < fd.view_count && vi < kMaxViews; ++vi) {
        GridSpec& g = fd.views[vi].grid;
        Doc* d = docs_.find_doc(g.doc);
        if (!d || d->ed.path.empty() || d->read_only) continue;
        const std::string full = full_path(d->ed.path);
        if (!full.starts_with(root + "/")) continue;
        const std::string rel = full.substr(root.size() + 1);
        PrUi::Notes& v = u.views[vi];
        const u64 key[5] = {d->id, d->ed.revision(), g.top_line * 1000003 + g.bottom(), u.comments.size() + static_cast<u64>(u.number) * 1000003, font.generation()};
        if (!std::equal(std::begin(key), std::end(key), std::begin(v.key))) {
            std::copy(std::begin(key), std::end(key), std::begin(v.key));
            v.notes.clear();
            v.cells.clear();
            for (const PrComment& c : u.comments) {
                if (c.path != rel || c.line <= 0 || c.reply_to || c.taken_out) continue;
                const u64 line = static_cast<u64>(c.line - 1);
                if (line < g.top_line || line >= g.bottom() || line >= d->ed.buf.line_count()) continue;
                if (std::ranges::any_of(v.notes, [&](const GridNote& x) { return x.line == line; })) continue;
                size_t answers = 0;
                for (const PrComment& a : u.comments) answers += a.reply_to == c.id;
                std::string said = "\xE2\x97\x86 " + c.author + ": " + gitui::first_line(c.body);  // ◆
                if (answers) said += "  (+" + std::to_string(answers) + ")";
                TextBox box;
                box.resize(std::min<u32>(width_of(said), 100), 1);
                put(box, font, 0, 0, said, ink::kAccent);
                v.cells.push_back(std::move(box.cells));
                const u64 start = d->ed.buf.line_start(line);
                v.notes.push_back({line, d->ed.col_between(start, d->ed.line_end(line)) + 3, nullptr, static_cast<u32>(v.cells.back().size())});
            }
            for (size_t k = 0; k < v.notes.size(); ++k) v.notes[k].cells = v.cells[k].data();
        }
        if (v.notes.empty()) continue;
        u.merged[vi].assign(g.notes.begin(), g.notes.end());
        for (const GridNote& n : v.notes)
            if (std::ranges::none_of(g.notes, [&](const GridNote& o) { return o.after(n.line); })) u.merged[vi].push_back(n);
        g.notes = u.merged[vi];
    }
}

// For the tests: the comments asked for, as "path:line author" each.
std::string PrFeature::dump() {
    if (!pr_ || pr_->comments.empty()) return "no comments";
    std::string out = "#" + std::to_string(pr_->number) + ":";
    for (const PrComment& c : pr_->comments) out += " " + c.path + ":" + std::to_string(c.line) + " " + c.author + (c.reply_to ? "(answer)" : "") + (c.taken_out ? "(taken out)" : "");
    size_t notes = 0;
    for (const PrUi::Notes& v : pr_->views) notes += v.notes.size();
    return out + " | notes " + std::to_string(notes);
}

}  // namespace blit

namespace blit {

// ---------------------------------------------------------------- the PR tab

// A pull request's tab: what it is, its description, its checks, its files,
// its conversation and its review threads, as Markdown in a read-only tab;
// Enter on a check opens its CI run, on a file its diff (blit's own diff
// tab, against the base it branches from), on a thread's comment its
// line. What it can be told (comment, approve, ask for changes, merge, the
// pending review's line comments sent as one review) is asked first.
struct PrTab {
    i64 number = 0;
    std::string root;  // (its repository)
    std::string base, head;
    struct Row {
        enum : u8 { kNone, kFile, kCheck, kComment, kPage } kind = kNone;
        std::string path;  // a file's
        i64 run = 0;       // a check's CI run
        PrComment comment;  // (itself, and not its place: the list is asked for again under the tab)
    };
    std::vector<Row> rows;  // by line
};

namespace {

const char* check_mark(CheckState s) {
    switch (s) {
        case CheckState::kPassed: return "\xE2\x9C\x93";
        case CheckState::kFailed: return "\xE2\x9C\x97";
        case CheckState::kRunning: return "\xE2\x97\x8F";
        case CheckState::kSkipped: return "\xE2\x8A\x98";
        case CheckState::kWaiting: break;
    }
    return "\xE2\x97\x8B";
}

}  // namespace

// Its page's address, as its tab or the last list has it ("": in neither).
std::string PrFeature::url_of(i64 n) {
    const std::string root = workspace_.git_root();
    if (std::string url = tabs_->url(root, n); !url.empty()) return url;
    if (!pr_ || pr_->listed != root) return {};
    const auto it = std::ranges::find(pr_->last, n, &PrInfo::number);
    return it == pr_->last.end() ? std::string() : it->url;
}

// "Git: Open the pull request in the browser": the one whose tab is in
// front or was opened last, else the branch's own (which the status bar has).
void PrFeature::browse() {
    i64 n = here();
    if (!n && branch_.key.starts_with(workspace_.git_root() + "\n") && branch_.state.starts_with('#')) n = std::atoll(branch_.state.c_str() + 1);
    if (!n) return status_.notify("No pull request open in a tab, and none known for this branch", 1);
    if (const std::string url = url_of(n); !url.empty()) return panels_.open_link_outside(url);
    server().pr_view(n, [this, n](const ForgeFault& f, const PrView& v) {
        if (failed(f)) return;
        if (v.url.empty()) return status_.notify(server().name() + " gave no address for #" + std::to_string(n), 1);
        panels_.open_link_outside(v.url);
    });
}

// The pull request's tab, made (or made again) from what the server says of it and of its lines' comments.
void PrFeature::tab(i64 n) {
    if (!pr_) pr_ = std::make_shared<PrUi>();
    server().pr_view(n, [this, n](const ForgeFault& f, const PrView& view) {
        if (failed(f)) return;
        server().pr_comments(n, [this, n, view](const ForgeFault& g, const std::vector<PrComment>& all) {
            (void)failed(g);
            // (its lines' comments kept, as comments() keeps them: threads, and the notes after the lines)
            PrUi& u = *pr_;
            u.number = n;
            u.root = workspace_.git_root();
            u.comments = g.ok() ? all : std::vector<PrComment>{};
            for (PrUi::Notes& v : u.views) v.key[0] = ~0ull;
            tab_fill(n, view);
        });
    });
}

void PrFeature::tab_fill(i64 n, const PrView& v) {
    auto tab = std::make_shared<PrTab>();
    tab->number = n;
    tab->root = workspace_.git_root();
    tab->base = v.base;
    tab->head = v.head;
    ForgeText text;
    auto put = [&](const std::string& line, PrTab::Row row = {}) {
        text.put(line);
        tab->rows.resize(text.lines);  // (those before it are nothing to go to)
        tab->rows.back() = std::move(row);
    };
    std::string said = v.author + " \xC2\xB7 " + tab->head + " \xE2\x86\x92 " + tab->base + " \xC2\xB7 " + v.state;
    if (!v.decision.empty()) said += " \xC2\xB7 " + v.decision;
    said += " \xC2\xB7 +" + std::to_string(v.additions) + " \xE2\x88\x92" + std::to_string(v.deletions);
    if (!v.merges.empty()) said += " \xC2\xB7 " + v.merges;
    text.title(n, v.title, said, v.url);
    if (!v.url.empty()) tab->rows.resize(text.lines), tab->rows.back().kind = PrTab::Row::kPage;
    text.description(v.body);
    text.section("Checks");
    put("");
    for (const PrCheck& c : v.checks) {
        PrTab::Row row;  // (its run opens in a CI run's tab)
        if (c.run) row.kind = PrTab::Row::kCheck, row.run = c.run;
        put(std::string(check_mark(c.state)) + " " + c.name, row);
    }
    if (v.checks.empty()) put("(none)");
    text.section("Files");
    put("");
    for (const PrView::File& f : v.files) {
        PrTab::Row row;
        row.kind = PrTab::Row::kFile;
        row.path = f.path;
        put(row.path + "  +" + std::to_string(f.additions) + " \xE2\x88\x92" + std::to_string(f.deletions), row);
    }
    text.conversation(v.conversation);
    text.section("Review threads");
    const PrUi& u = *pr_;
    bool any = false;
    for (const PrComment& c : u.comments) {
        if (c.reply_to) continue;
        any = true;
        put("");
        PrTab::Row row;
        row.kind = PrTab::Row::kComment;
        row.comment = c;
        put("### " + c.path + (c.taken_out ? " (taken out)" : c.line ? ":" + std::to_string(c.line) : " (changed since)"), row);
        auto one = [&](const PrComment& x) {
            PrTab::Row r;
            r.kind = PrTab::Row::kComment;
            r.comment = x;
            const std::string lead = x.reply_to ? "  " : "";
            std::string b = x.body;
            std::replace(b.begin(), b.end(), '\n', ' ');
            put(lead + x.author + ": " + b, r);
        };
        one(c);
        for (size_t j = 0; j < u.comments.size(); ++j)
            if (u.comments[j].reply_to == c.id) one(u.comments[j]);
    }
    if (!any) put(""), put("(none)");
    if (const auto mine = u.pending.find({tab->root, n}); mine != u.pending.end()) {
        text.section("Pending review");
        put("");
        for (const PrComment& p : mine->second) {
            PrTab::Row row;
            row.kind = PrTab::Row::kFile;
            row.path = p.path;
            put(p.path + ":" + std::to_string(p.line) + "  " + p.body, row);
        }
    }
    tabs_->open(tab->root, n, std::move(text.text), v.url).prtab = tab;
    // (the base and the pull request's head fetched, for its files' diffs: refs/blit/pr/N)
    const std::string root = workspace_.git_root();
    if (!root.empty() && is_remote(root))  // (there: by blit's git, which runs where the repository is)
        repo_.git_text(0, {"fetch", "--quiet", "origin", tab->base, "+pull/" + std::to_string(n) + "/head:refs/blit/pr/" + std::to_string(n)}, "Fetch #" + std::to_string(n));
    else if (!root.empty())
        scripts_.script_run({"git", "fetch", "--quiet", "origin", tab->base, "+pull/" + std::to_string(n) + "/head:refs/blit/pr/" + std::to_string(n)}, root, [](int, const std::string&, const std::string&) {});
    status_.redraw();
}

// Enter in a pull request's tab: its page, a check's CI run, a file's diff, a comment's line.
bool PrFeature::tab_key(const SDL_KeyboardEvent& k) {
    Doc* d = docs_.front_doc();
    if (!d || !d->prtab || (k.key != SDLK_RETURN && k.key != SDLK_KP_ENTER) || (k.mod & (SDL_KMOD_CTRL | SDL_KMOD_ALT | SDL_KMOD_GUI | SDL_KMOD_SHIFT))) return false;
    const PrTab t = *d->prtab;
    const u64 line = d->ed.buf.line_of(d->ed.cursor());
    panels_.key_taken();
    if (line >= t.rows.size()) return true;
    const PrTab::Row& r = t.rows[line];
    switch (r.kind) {
        case PrTab::Row::kPage: panels_.open_link_outside(tabs_->url(t.root, t.number)); break;
        case PrTab::Row::kCheck: forge_.ci_show_run(r.run, "run " + std::to_string(r.run)); break;
        case PrTab::Row::kFile: {
            const std::string pr = "refs/blit/pr/" + std::to_string(t.number);
            repo_.git_open_view({"diff", "--no-ext-diff", "--src-prefix=a/", "--dst-prefix=b/", "origin/" + t.base + "..." + pr, "--", git_pathspec(r.path)}, std::string(gitui::name_of(r.path)) + " (#" + std::to_string(t.number) + ")", gitui::kViewOther, r.path);
            break;
        }
        case PrTab::Row::kComment:
            if (pr_ && pr_->number == t.number && pr_->root == t.root && !std::ranges::contains(pr_->comments, r.comment.id, &PrComment::id))
                status_.notify("That comment is no longer on #" + std::to_string(t.number), 1);
            else comment_menu(t.number, r.comment);
            break;
        default: break;
    }
    return true;
}

// The pull request whose tab is in front (else the last one opened): 0 if
// none, or it is of another repository than the one worked in.
i64 PrFeature::here() {
    const std::string root = workspace_.git_root();
    if (const ForgeTabs::Key* front = tabs_->front()) return front->first == root ? front->second : 0;
    return pr_ && pr_->root == root ? pr_->number : 0;
}

// What is told to it from its tab: a comment, a review, a merge (asked first).
void PrFeature::tell(const std::string& what) {
    if (what == "browse") return browse();
    const i64 n = here();
    if (!n) return status_.notify("No pull request open in a tab", 1);
    const std::string tag = "#" + std::to_string(n);
    auto again = [this, n](const ForgeFault& f) {
        if (!failed(f)) tab(n);
    };
    if (what == "comment") {
        forge_comment(status_, tag, server().name(), [this, n, again](const std::string& text) { server().pr_comment(n, text, again); });
    } else if (what == "merge") {
        merge(n);
    } else if (what == "approve" || what == "request-changes") {
        review(n, what);
    }
}

// A comment on the line the cursor is on, kept for the pull request's pending
// review. The server counts lines as the pull request's own files have them,
// and the file here may be another branch's, or changed since: the line is
// looked for in the pull request's text (its head, fetched), and one that is
// not there as it is here is not commented on.
void PrFeature::pending_add() {
    const i64 n = here();
    if (!n) return status_.notify("No pull request open in a tab", 1);
    Doc& d = *docs_.front_doc();
    const std::string root = workspace_.git_root();
    const std::string rel = d.ed.path.empty() ? std::string() : path_in_repo(root, full_path(d.ed.path));
    if (rel.empty()) return status_.notify("Not a file of the repository", 1);
    // Asked for while the comment is typed: whichever is last goes on.
    struct Line {
        u64 here = 0;
        i64 there = -1;     // (from 0, in the pull request's file; -1: not there)
        std::string why;    // (it could not be looked for)
        std::string text;   // the comment
        bool looked = false;
    };
    auto line = std::make_shared<Line>();
    line->here = d.ed.buf.line_of(d.ed.cursor());
    auto add = [this, n, root, rel, line] {
        if (!line->looked || line->text.empty()) return;
        PrUi& u = *pr_;
        const std::string tag = "#" + std::to_string(n), at = rel + ":" + std::to_string(line->here + 1);
        if (line->there < 0) {
            u.unsaid = std::move(line->text);
            return status_.notify("Not added: " + (line->why.empty() ? at + " is not a line of " + tag + " as it is here (check out " + tag + " to comment on its lines)" : line->why), 1);
        }
        PrComment c;
        c.path = rel, c.line = line->there + 1, c.body = std::move(line->text);
        std::vector<PrComment>& pending = u.pending[{root, n}];
        pending.push_back(std::move(c));
        status_.notify(std::to_string(pending.size()) + (pending.size() == 1 ? " comment" : " comments") + " in the pending review of " + tag +
                       (static_cast<u64>(line->there) == line->here ? "" : " (its line " + std::to_string(line->there + 1) + ")"));
        if (tabs_->has(root, n) && workspace_.git_root() == root) tab(n);
    };
    std::vector<Piece> pieces;
    d.ed.buf.snapshot(&pieces);
    const std::string head = "refs/blit/pr/" + std::to_string(n);
    repo_.git_ask({"fetch", "--quiet", "origin", "+refs/pull/" + std::to_string(n) + "/head:" + head}, "Fetch #" + std::to_string(n),
                  [this, n, rel, head, line, add, lines = line_hashes(pieces), encoding = d.encoding](bool, const std::string&) {
        // (Not fetched: as it was when its tab was opened, if it was then.)
        repo_.git_ask({"cat-file", "--filters", head + ":" + rel}, {}, [n, rel, line, add, lines, encoding](bool ok, std::string text) {
            line->looked = true;
            if (!ok) line->why = rel + " could not be read as it is in #" + std::to_string(n);
            else {
                std::string utf8;
                if (encoding && encoding_decode(text, static_cast<Encoding>(encoding), &utf8)) text = std::move(utf8);
                line->there = line->here < lines.size() ? line_now(diff_lines(lines, line_hashes(text)), line->here) : -1;
            }
            add();
        });
    });
    status_.ask("Comment on " + rel + ":" + std::to_string(line->here + 1), std::exchange(pr_->unsaid, {}), [line, add](const std::string& text) {
        line->text = text;
        add();
    });
}

// A pending review sent, as one review: its line comments, with a verdict and
// a word. The pull request's in front, else the one there is, else asked which.
void PrFeature::pending_submit() {
    const std::string root = workspace_.git_root();
    std::vector<i64> of;
    if (pr_)
        for (const auto& [key, comments] : pr_->pending)
            if (key.first == root) of.push_back(key.second);
    if (of.empty()) return status_.notify("No pending review", 1);
    if (const i64 n = here(); std::ranges::contains(of, n)) return pending_send(n);
    if (of.size() == 1) return pending_send(of[0]);
    std::vector<std::string> rows;
    for (const i64 n : of) {
        const size_t count = pr_->pending[{root, n}].size();
        rows.push_back("#" + std::to_string(n) + "  \xC2\xB7 " + std::to_string(count) + (count == 1 ? " line comment" : " line comments"));
    }
    status_.choose("Send the pending review of", std::move(rows), [this, of](int k) {
        if (k >= 0 && static_cast<size_t>(k) < of.size()) pending_send(of[static_cast<size_t>(k)]);
    });
}

void PrFeature::pending_send(i64 n) {
    const std::string tag = "#" + std::to_string(n);
    const std::pair<std::string, i64> key{workspace_.git_root(), n};
    status_.choose("Send the review of " + tag, {"Comment", "Approve", "Ask for changes"}, [this, n, tag, key](int k) {
        if (k < 0 || k > 2) return;
        status_.ask("The review's own words", {}, [this, n, tag, key, k](const std::string& body) -> std::string {
            const auto it = pr_->pending.find(key);
            if (it == pr_->pending.end() || workspace_.git_root() != key.first) return status_.notify("No pending review of " + tag, 1), std::string();
            const size_t count = it->second.size();
            if (!status_.confirm("Send a review of " + tag + " with " + std::to_string(count) + (count == 1 ? " line comment" : " line comments") + " on " + server().name() + "?", "Send")) return {};
            // (Taken out while it is sent, so that it is not sent twice, and back if it was not.)
            std::vector<PrComment> sent = std::move(it->second);
            pr_->pending.erase(it);
            server().pr_review(n, k == 0 ? PrVerdict::kComment : k == 1 ? PrVerdict::kApprove : PrVerdict::kRequestChanges, body, sent, [this, n, key, sent](const ForgeFault& f) {
                if (failed(f)) {
                    std::vector<PrComment>& back = pr_->pending[key];
                    back.insert(back.begin(), sent.begin(), sent.end());
                    return;
                }
                status_.notify("Review sent");
                if (workspace_.git_root() == key.first) tab(n);
            });
            return {};
        });
    });
}

// The branch a pull request is made of, and what was found of it.
struct PrFeature::Branch {
    std::string root, name, subject;  // (the repository; the branch; its last commit's title)
    std::string remote, url;          // where it is pushed to
    std::string base;                 // the branch the pull request goes into
    bool push = false;                // the server does not have it as it is here
    i64 commits = 0;                  // (and so many of its commits are not there)
    bool pushed = false;              // it has been since
};

// "Git: Make a pull request of this branch…": whether the server has the
// branch, and which one it would go into, looked up; its title (the last
// commit's, to change) and its description asked for; then the branch pushed,
// where it has to be, and the pull request made (both asked first, as one).
void PrFeature::create() {
    auto b = std::make_shared<Branch>();
    b->root = workspace_.git_root();
    if (b->root.empty()) return status_.notify("Not in a git repository");
    if (forge_.gitlab_origin()) return status_.notify("Merge requests are not made in blit: origin is on a GitLab", 1);
    if (!forge_.forge_served("Pull requests")) return;
    const GitStatus* st = repo_.git_status_known();
    if (!st) return status_.notify("Git has not read the repository yet", 1);
    const bool jj = st->kind == VcsKind::kJj;  // (its bookmark is the Git tab's to push: git has no branch checked out there)
    b->remote = server().pr_remote(*st);
    if (b->remote.empty() && !jj) return status_.notify(st->remotes.empty() ? "No remote to push to: \"Git: Add a remote\xE2\x80\xA6\" adds one" : "Which remote to push to is not known: git config remote.pushDefault NAME says", 1);
    if (jj) b->name = st->branch;
    GitSteps look = [b, jj](const GitCaller& git, std::string* why) {
        const auto line = [&git](std::vector<std::string> args, std::string* out) {
            const GitRan r = git(args, {}, {});
            *out = gitui::first_line(r.out);
            return r.code == 0 && !out->empty();
        };
        if (!jj && !line({"symbolic-ref", "--quiet", "--short", "HEAD"}, &b->name)) b->name.clear();
        if (b->name.empty()) return *why = "No branch checked out: make one for the change", false;
        std::string head, known;
        if (!line({"rev-parse", "--verify", "--quiet", "HEAD"}, &head)) return *why = "No commit on " + b->name + " yet", false;
        (void)line({"log", "-1", "--format=%s"}, &b->subject);
        (void)line({"remote", "get-url", "--push", b->remote}, &b->url);
        if (jj) return true;
        // (Asked of the server: what was last fetched of it may be of a branch deleted there since.)
        const std::string ref = "refs/heads/" + b->name;
        const GitRan there = git({"ls-remote", b->remote, ref}, {}, {});
        if (there.code != 0) return *why = b->remote + " could not be asked for " + b->name + ": " + push_refusal(there.err), false;
        // (gh goes by what is known of it here as well.)
        (void)line({"rev-parse", "--verify", "--quiet", "refs/remotes/" + b->remote + "/" + b->name}, &known);
        b->push = known != head || ("\n" + there.out).find("\n" + head + "\t" + ref + "\n") == std::string::npos;
        std::string count;
        if (b->push && line({"rev-list", "--count", "HEAD", "--not", "--remotes=" + b->remote}, &count)) b->commits = std::atoll(count.c_str());
        return true;
    };
    if (!jj) net_log("git ls-remote", b->root);
    // (Among git's actions, not its readings, which would wait for the server.)
    repo_.git_steps(std::move(look), "Look for the branch on " + b->remote, true, [this, b](bool ok, const std::string& why) {
        if (!ok) return status_.notify(why, 1);
        if (workspace_.git_root() != b->root) return;
        server().pr_base([this, b](const ForgeFault& f, const PrBase& base) {
            if (failed(f) || workspace_.git_root() != b->root) return;
            // (A fork's main may go into the main it is a fork of.)
            const std::string own = github_repo(b->url);
            const bool fork = !base.repo.empty() && !own.empty() && !std::ranges::equal(own, base.repo, [](unsigned char x, unsigned char y) { return std::tolower(x) == std::tolower(y); });
            if (base.branch == b->name && !fork) return status_.notify(b->name + " is the branch it would go into: make one for the change", 1);
            b->base = base.branch;
            create_ask(b);
        });
    });
}

void PrFeature::create_ask(std::shared_ptr<Branch> b) {
    if (!pr_) pr_ = std::make_shared<PrUi>();
    const std::pair<std::string, std::string> key{b->root, b->name};
    const auto kept = pr_->drafts.find(key);
    status_.ask("Title", kept == pr_->drafts.end() ? b->subject : kept->second.title, [this, b, key](const std::string& title) {
        if (title.empty()) return;
        PrUi::Draft& draft = pr_->drafts[key];
        draft.title = title;
        status_.ask("Description", draft.body, [this, b, key, title](const std::string& body) {
            pr_->drafts[key] = {title, body};
            const std::string on = " a pull request on " + server().name() + " of ", said = ": \xE2\x80\x9C" + title + "\xE2\x80\x9D?";
            const std::string commits = b->commits ? " (" + std::to_string(b->commits) + (b->commits == 1 ? " commit)" : " commits)") : std::string();
            if (b->push ? !status_.confirm("Push " + b->name + commits + " to " + b->remote + ", then make" + on + "it" + said, "Push and make it")
                        : !status_.confirm("Make" + on + "this branch" + said, "Make it"))
                return;
            create_send(b, {b->name, b->base, title, body});
        });
    });
}

// The branch pushed, if it has to be, under its own name; and the request
// made only once it is there, and is still the one checked out (which gh takes).
void PrFeature::create_send(std::shared_ptr<Branch> b, const PrNew& pr) {
    // (What was typed stays, for the next time it is asked for.)
    const auto not_made = [this, b](const std::string& why, const std::string& detail) {
        const std::string said = (b->pushed ? b->name + " was pushed to " + b->remote + ", but no pull request made: " : "No pull request made: ") + why + " (its title and description are kept)";
        status_.notify(said, 1, detail.empty() ? std::string() : said + "\n" + detail);
    };
    const auto make = [this, b, pr, not_made] {
        if (workspace_.git_root() != b->root) return not_made("another repository was opened", {});
        server().pr_create(pr, [this, b, not_made](const ForgeFault& f, const i64& made) {
            if (!f.ok()) return not_made(f.why, {});
            pr_->drafts.erase({b->root, b->name});
            status_.notify("Made " + (made ? "#" + std::to_string(made) : std::string("a pull request")));
            if (made && workspace_.git_root() == b->root) tab(made);
        });
    };
    if (repo_.git_vcs().kind() == VcsKind::kJj) return make();
    auto detail = std::make_shared<std::string>();
    GitSteps push = [b, detail](const GitCaller& git, std::string* why) {
        if (b->push) {
            const std::string ref = "refs/heads/" + b->name;
            const GitRan r = git({"push", "-u", b->remote, ref + ":" + ref}, {}, {});
            if (r.code != 0) return *detail = r.err, *why = b->name + " could not be pushed to " + b->remote + ": " + push_refusal(r.err), false;
            b->pushed = true;
        }
        if (gitui::first_line(git({"symbolic-ref", "--quiet", "--short", "HEAD"}, {}, {}).out) != b->name) return *why = b->name + " is no longer the branch checked out", false;
        return true;
    };
    if (b->push) net_log("git push", b->root);
    repo_.git_steps(std::move(push), b->push ? "Push" : "Make a pull request", true, [not_made, make, detail](bool ok, const std::string& why) {
        if (!ok) return not_made(why, *detail);
        make();
    });
}

}  // namespace blit

namespace blit {

// The Git tab's word on the branch checked out: its pull request and its
// checks ("#12 ✓3 ✗1 ●1"), asked of the server in the background, again a
// minute after it was last asked or when the branch changes; only for a
// repository with a remote on GitHub, a Gitea or a Forgejo.
std::string PrFeature::branch_state(const std::string& root, const std::string& branch) {
    PrBranch& b = branch_;
    const std::string key = root + "\n" + branch;
    const u64 now = SDL_GetTicksNS();
    if (key != b.key) b.key = key, b.state.clear(), b.at_ns = 0;
    if (b.asking || (b.at_ns && now - b.at_ns < 60'000'000'000ull)) return b.state;
    b.at_ns = now;
    b.asking = true;
    auto got = [this, key](const std::string& said) {
        PrBranch& p = branch_;
        p.asking = false;
        if (p.key != key || p.state == said) return;
        p.state = said;
        status_.redraw();
    };
    if (forge_.gitlab_origin()) forge_.gitlab_branch_state(root, branch, got);  // (its merge request and pipeline: through glab)
    else server().pr_of_branch(root, branch, [got](i64 n, const std::vector<PrCheck>& checks) { got(n ? "#" + std::to_string(n) + checks_said(checks) : std::string()); });
    return b.state;
}

}  // namespace blit

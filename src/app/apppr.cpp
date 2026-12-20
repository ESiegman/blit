// Pull requests, through GitHub's own command, gh (its sign-in, its idea of
// which repository this is): the open ones listed; one checked out, its
// changes shown, the comments on its lines listed (each gone to, and
// answered) and shown after those lines in the files; and one approved,
// sent back for changes, or commented on. Each runs in the background;
// what posts to GitHub asks first.
#include <algorithm>
#include <cstdlib>

#include <SDL3/SDL.h>
#include <memory>

#include "apppr.hpp"
#include "appgitlab.hpp"
#include "appci.hpp"
#include "doc.hpp"
#include "docsaccess.hpp"
#include "frame.hpp"
#include "fsio.hpp"
#include "gitpanel.hpp"
#include "json.hpp"
#include "look.hpp"
#include "remote.hpp"
#include "textbox.hpp"

namespace blit {

struct PrInfo {
    i64 number = 0;
    std::string title, author, branch, base, decision;
    bool draft = false;
};

struct PrComment {
    i64 id = 0, reply_to = 0;
    std::string path, author, body;
    i64 line = 0;  // in the pull request's version of the file (0: the line has changed since: not placed)
    bool taken_out = false;  // on a line the pull request takes out (its side is LEFT, its line the base's): listed, not placed
};

struct PrUi {
    std::vector<PrInfo> open;
    i64 number = 0;                  // the one the comments are of
    // The pending review's line comments, kept until it is sent (of pending_number).
    struct Pending {
        std::string path;
        i64 line = 0;
        std::string body;
    };
    std::vector<Pending> pending;
    i64 pending_number = 0;
    std::vector<PrComment> comments;
    // The notes after the commented lines on show, for each view.
    struct Notes {
        u64 key[5] = {};
        std::vector<GridNote> notes;
        std::vector<std::vector<u32>> cells;
    } views[kMaxViews];
    std::vector<GridNote> merged[kMaxViews];
};

namespace {

std::string gh_program() {
    const char* own = std::getenv("BLIT_GH");  // (the tests: a stand-in)
    return own && *own ? own : "gh";
}

std::string first_line(std::string_view s) {
    const size_t nl = s.find('\n');
    std::string out(s.substr(0, nl));
    std::erase(out, '\r');
    return out;
}

// What gh said when it failed (or, never run, why: gh not installed).

}  // namespace

// The command gh is run with, in the repository (its answer to done). A
// repository on another machine: gh runs here, pointed at it by -R (its
// origin's GitHub name), and gh api's {owner}/{repo} spelt out.
void PrFeature::run(std::vector<std::string> args, std::function<void(int, const std::string&, const std::string&)> done) {
    const std::string root = workspace_.git_root();
    if (root.empty()) return status_.notify("Not in a git repository");
    std::string cwd = root;
    if (!gh_there(args, &cwd)) return;
    args.insert(args.begin(), gh_program());
    scripts_.script_run(std::move(args), cwd, std::move(done));
}

// For a repository on another machine (gh_run's): false, said, when gh
// cannot be pointed at it.
bool PrFeature::gh_there(std::vector<std::string>& args, std::string* cwd) {
    const std::string root = workspace_.git_root();
    std::string host, there;
    if (!split_remote(root, &host, &there)) return true;
    const std::string repo = github_repo(repo_.git_origin());
    if (repo.empty()) {
        status_.notify("The repository on " + host + " has no origin on GitHub, which gh needs", 1);
        return false;
    }
    for (std::string& a : args)
        for (size_t at = a.find("{owner}/{repo}"); at != std::string::npos; at = a.find("{owner}/{repo}", at + repo.size())) a.replace(at, 14, repo);
    if (!args.empty() && args[0] != "api") args.insert(args.begin() + static_cast<std::ptrdiff_t>(std::min<size_t>(2, args.size())), {"-R", repo});
    const char* home = SDL_getenv("HOME");
    *cwd = home && *home ? home : "/";
    return true;
}

// "Git: Pull requests…": the open ones, then what to do with the one chosen.
void PrFeature::list() {
    if (forge_.gitlab_origin()) return forge_.gitlab_mrs();  // (GitLab's merge requests: through glab, appgitlab.cpp)
    if (const std::string f = forge_.git_forge(); !f.empty() && f != "github")  // (Gitea's, Bitbucket's, sourcehut's: neither gh nor glab)
        return status_.notify("Pull requests in blit are GitHub's (through gh) and GitLab's (through glab): origin is on a " + f + " server", 1);
    if (!pr_) pr_ = std::make_shared<PrUi>();
    run({"pr", "list", "--limit", "50", "--json", "number,title,author,headRefName,baseRefName,isDraft,reviewDecision"},
           [this](int code, const std::string& out, const std::string& err) {
               if (code != 0) return status_.notify(gh_failed(code, out, err), code < 0 ? 1 : 0);
               PrUi& u = *pr_;
               u.open.clear();
               json::Doc doc;
               if (doc.parse(out))
                   for (const json::Value p : doc.root()) {
                       PrInfo i;
                       i.number = p["number"].integer();
                       i.title = std::string(p["title"].str());
                       i.author = std::string(p["author"]["login"].str());
                       i.branch = std::string(p["headRefName"].str());
                       i.base = std::string(p["baseRefName"].str());
                       i.draft = p["isDraft"].boolean();
                       i.decision = std::string(p["reviewDecision"].str());
                       u.open.push_back(std::move(i));
                   }
               if (u.open.empty()) return status_.notify("No open pull requests");
               std::vector<std::string> rows;
               for (const PrInfo& i : u.open) {
                   std::string state = i.draft ? "draft" : i.decision == "APPROVED" ? "approved" : i.decision == "CHANGES_REQUESTED" ? "changes asked for" : "";
                   rows.push_back("#" + std::to_string(i.number) + "  " + i.title + "  \xC2\xB7 " + i.author + ", " + i.branch + (state.empty() ? "" : "  \xC2\xB7 " + state));
               }
               status_.choose("Pull requests", std::move(rows), [this](int k) {
                   if (k >= 0 && static_cast<size_t>(k) < pr_->open.size()) menu(pr_->open[static_cast<size_t>(k)].number);
               });
           });
}

void PrFeature::menu(i64 n) {
    const std::string tag = "#" + std::to_string(n);
    std::vector<std::string> rows = {"Check out " + tag, "Show the changes of " + tag, "The comments on its lines", "Approve " + tag, "Ask for changes to " + tag + "\xE2\x80\xA6",
                                     "Comment on " + tag + "\xE2\x80\xA6", "Open " + tag + " in a tab"};
    status_.choose("Pull request " + tag, std::move(rows), [this, n](int k) {
        switch (k) {
            case 0: checkout(n); break;
            case 1: changes(n); break;
            case 2: comments(n, true); break;
            case 3: review(n, "approve"); break;
            case 4: review(n, "request-changes"); break;
            case 5: review(n, "comment"); break;
            case 6: tab(n); break;
            default: break;
        }
    });
}

// Checked out (gh makes or updates its branch), and its comments asked for:
// they show after their lines in the files from then on.
void PrFeature::checkout(i64 n) {
    if (is_remote(workspace_.git_root())) {  // (gh would check it out here: there, git fetches its head as a branch, pr-N, and it is switched to)
        const std::string branch = "pr-" + std::to_string(n);
        repo_.git_run({"fetch", "origin", "+pull/" + std::to_string(n) + "/head:" + branch}, "Fetch #" + std::to_string(n));
        repo_.git_act({"switch", branch}, "Switch to " + branch, {});
        comments(n, false);
        return;
    }
    run({"pr", "checkout", std::to_string(n)}, [this, n](int code, const std::string& out, const std::string& err) {
        if (code != 0) return status_.notify(gh_failed(code, out, err), code < 0 ? 1 : 0);
        repo_.git_switch_mark();  // (its branch's working set back without asking: it was checked out here)
        repo_.git_refresh();
        session_.reload_changed();  // (the files are the pull request's now)
        status_.notify("Checked out #" + std::to_string(n));
        comments(n, false);
    });
}

// Its changes, as gh gives them, in a tab of their own, coloured as a diff.
void PrFeature::changes(i64 n) {
    run({"pr", "diff", std::to_string(n), "--color", "never"}, [this, n](int code, const std::string& out, const std::string& err) {
        if (code != 0) return status_.notify(gh_failed(code, out, err), code < 0 ? 1 : 0);
        std::string text;
        std::vector<u32> off;
        std::vector<u8> style;
        for (size_t at = 0; at < out.size();) {
            size_t nl = out.find('\n', at);
            if (nl == std::string::npos) nl = out.size();
            const std::string_view line(out.data() + at, nl - at);
            at = nl + 1;
            const u8 st = line.starts_with("+++") || line.starts_with("---") || line.starts_with("diff ") || line.starts_with("index ") ? 4
                          : line.starts_with("@@")                                                                             ? 3
                          : line.starts_with("+")                                                                              ? 1
                          : line.starts_with("-")                                                                              ? 2
                                                                                                                               : 0;
            if (style.empty() || style.back() != st) off.push_back(static_cast<u32>(text.size())), style.push_back(st);
            text += line;
            text += '\n';
        }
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
    run({"api", "repos/{owner}/{repo}/pulls/" + std::to_string(n) + "/comments", "--paginate"}, [this, n, show](int code, const std::string& out, const std::string& err) {
        if (code != 0) return status_.notify(gh_failed(code, out, err), code < 0 ? 1 : 0);
        PrUi& u = *pr_;
        u.number = n;
        u.comments.clear();
        json::Doc doc;
        if (doc.parse(out))
            for (const json::Value c : doc.root()) {
                PrComment m;
                m.id = c["id"].integer();
                m.reply_to = c["in_reply_to_id"].integer();
                m.path = std::string(c["path"].str());
                m.author = std::string(c["user"]["login"].str());
                m.body = std::string(c["body"].str());
                m.line = c["line"].integer();
                m.taken_out = c["side"].str() == "LEFT";
                u.comments.push_back(std::move(m));
            }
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
        for (const size_t i : order) {
            const PrComment& c = u.comments[i];
            rows.push_back((c.reply_to ? "    " : "") + c.path + (c.taken_out ? " (taken out)" : c.line ? ":" + std::to_string(c.line) : " (changed since)") + "  " + c.author + ": " + first_line(c.body));
        }
        status_.choose("Comments on #" + std::to_string(n), std::move(rows), [this, order](int k) {
            if (k < 0 || static_cast<size_t>(k) >= order.size()) return;
            comment_menu(order[static_cast<size_t>(k)]);
        });
    });
}

// A comment chosen: gone to (its file, at its line; one on a line taken
// out, the file), or answered.
void PrFeature::comment_menu(size_t i) {
    PrUi& u = *pr_;
    if (i >= u.comments.size()) return;
    const PrComment c = u.comments[i];
    const i64 line = c.taken_out ? 0 : c.line;
    status_.choose(c.author + ": " + first_line(c.body), {"Go to " + c.path + (line ? ":" + std::to_string(line) : ""), "Answer\xE2\x80\xA6"}, [this, c, line](int k) {
        if (k == 0) {
            input_.remember_place();
            if (!docs_.open_file((workspace_.git_root() + "/" + c.path).c_str())) return;
            if (line > 0) {
                Editor& ed = docs_.front_doc()->ed;
                ed.move_to(ed.buf.line_start(std::min<u64>(static_cast<u64>(line - 1), ed.buf.line_count() - 1)), false);
                docs_.cursor_shown();
            }
        } else if (k == 1) {
            const i64 to = c.reply_to ? c.reply_to : c.id;  // (an answer goes to the thread's first comment)
            status_.ask("Answer " + c.author, {}, [this, to](const std::string& text) {
                if (text.empty() || !status_.confirm("Post this answer on GitHub?\n\n" + text, "Post")) return;
                const i64 n = pr_->number;
                run({"api", "-X", "POST", "repos/{owner}/{repo}/pulls/" + std::to_string(n) + "/comments/" + std::to_string(to) + "/replies", "-f", "body=" + text},
                       [this, n](int code, const std::string& out, const std::string& err) {
                           if (code != 0) return status_.notify(gh_failed(code, out, err), code < 0 ? 1 : 0);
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
        const std::string what = kind == "approve" ? "Approve #" + std::to_string(n) + " on GitHub?" : kind == "request-changes" ? "Ask for changes to #" + std::to_string(n) + " on GitHub?" : "Post this comment on #" + std::to_string(n) + " on GitHub?";
        if (!status_.confirm(what + (text.empty() ? std::string() : "\n\n" + text), kind == "approve" ? "Approve" : "Post")) return;
        std::vector<std::string> args = {"pr", "review", std::to_string(n), "--" + kind};
        if (!text.empty()) args.insert(args.end(), {"--body", text});
        run(std::move(args), [this, kind, n](int code, const std::string& out, const std::string& err) {
            if (code != 0) return status_.notify(gh_failed(code, out, err), code < 0 ? 1 : 0);
            status_.notify(kind == "approve" ? "Approved #" + std::to_string(n) : kind == "request-changes" ? "Asked for changes to #" + std::to_string(n) : "Commented on #" + std::to_string(n));
        });
    };
    if (kind == "approve") return send({});
    status_.ask(kind == "request-changes" ? "What should change" : "Comment", {}, [send](const std::string& text) {
        if (!text.empty()) send(text);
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
                std::string said = "\xE2\x97\x86 " + c.author + ": " + first_line(c.body);  // ◆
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
            if (std::ranges::none_of(g.notes, [&](const GridNote& o) { return o.line == n.line; })) u.merged[vi].push_back(n);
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
    std::string base, head;
    struct Row {
        enum : u8 { kNone, kFile, kCheck, kComment } kind = kNone;
        std::string path;  // a file's
        i64 run = 0;       // a check's CI run
        size_t comment = 0;
    };
    std::vector<Row> rows;  // by line
};

namespace {

std::string pr_mark(std::string_view status, std::string_view conclusion, std::string_view state) {
    if (!state.empty()) {  // (a status, not a check run: SUCCESS, FAILURE, PENDING, ERROR)
        if (state == "SUCCESS") return "\xE2\x9C\x93";
        if (state == "FAILURE" || state == "ERROR") return "\xE2\x9C\x97";
        return "\xE2\x97\x8B";
    }
    if (status != "COMPLETED") return status == "IN_PROGRESS" ? "\xE2\x97\x8F" : "\xE2\x97\x8B";
    if (conclusion == "SUCCESS") return "\xE2\x9C\x93";
    if (conclusion == "FAILURE" || conclusion == "TIMED_OUT" || conclusion == "STARTUP_FAILURE" || conclusion == "ACTION_REQUIRED") return "\xE2\x9C\x97";
    return "\xE2\x8A\x98";
}

std::string lower_words(std::string s) {
    for (char& c : s) c = c == '_' ? ' ' : static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

}  // namespace

// The pull request's tab, made (or made again) from what gh says of it and of its lines' comments.
void PrFeature::tab(i64 n) {
    if (!pr_) pr_ = std::make_shared<PrUi>();
    const std::string fields = "number,title,body,author,state,isDraft,reviewDecision,headRefName,baseRefName,additions,deletions,files,statusCheckRollup,comments,mergeable,url";
    run({"pr", "view", std::to_string(n), "--json", fields}, [this, n](int code, const std::string& out, const std::string& err) {
        if (code != 0) return status_.notify(gh_failed(code, out, err), code < 0 ? 1 : 0);
        auto view = std::make_shared<std::string>(out);
        run({"api", "repos/{owner}/{repo}/pulls/" + std::to_string(n) + "/comments", "--paginate"}, [this, n, view](int code2, const std::string& out2, const std::string& err2) {
            if (code2 != 0) status_.notify(gh_failed(code2, out2, err2), code2 < 0 ? 1 : 0);
            // (its lines' comments kept, as pr_comments keeps them: threads, and the notes after the lines)
            PrUi& u = *pr_;
            u.number = n;
            u.comments.clear();
            json::Doc cdoc;
            if (code2 == 0 && cdoc.parse(out2))
                for (const json::Value c : cdoc.root()) {
                    PrComment m;
                    m.id = c["id"].integer();
                    m.reply_to = c["in_reply_to_id"].integer();
                    m.path = std::string(c["path"].str());
                    m.author = std::string(c["user"]["login"].str());
                    m.body = std::string(c["body"].str());
                    m.line = c["line"].integer();
                    m.taken_out = c["side"].str() == "LEFT";
                    u.comments.push_back(std::move(m));
                }
            for (PrUi::Notes& v : u.views) v.key[0] = ~0ull;
            tab_fill(n, *view);
        });
    });
}

void PrFeature::tab_fill(i64 n, const std::string& view) {
    json::Doc doc;
    if (!doc.parse(view)) return status_.notify("gh's answer could not be read", 1);
    const json::Value v = doc.root();
    auto tab = std::make_shared<PrTab>();
    tab->number = n;
    tab->base = std::string(v["baseRefName"].str());
    tab->head = std::string(v["headRefName"].str());
    std::string text;
    auto put = [&](const std::string& line, PrTab::Row row = {}) {
        text += line + "\n";
        tab->rows.push_back(std::move(row));
    };
    auto put_block = [&](std::string_view body) {
        for (size_t at = 0; at <= body.size();) {
            const size_t nl = std::min(body.find('\n', at), body.size());
            std::string l(body.substr(at, nl - at));
            std::erase(l, '\r');
            put(l);
            at = nl + 1;
        }
    };
    put("# #" + std::to_string(n) + " " + std::string(v["title"].str()));
    put("");
    std::string state = lower_words(std::string(v["state"].str()));
    if (v["isDraft"].boolean()) state = "draft";
    std::string said = std::string(v["author"]["login"].str()) + " \xC2\xB7 " + tab->head + " \xE2\x86\x92 " + tab->base + " \xC2\xB7 " + state;
    if (const std::string d(v["reviewDecision"].str()); !d.empty()) said += " \xC2\xB7 " + lower_words(d);
    said += " \xC2\xB7 +" + std::to_string(v["additions"].integer()) + " \xE2\x88\x92" + std::to_string(v["deletions"].integer());
    if (const std::string m(v["mergeable"].str()); !m.empty() && m != "UNKNOWN") said += " \xC2\xB7 " + lower_words(m);
    put(said);
    put("");
    put("## Description");
    put("");
    const std::string body(v["body"].str());
    if (body.find_first_not_of(" \n\r") == std::string::npos) put("(none)");
    else put_block(docs_markdown(body));
    put("");
    put("## Checks");
    put("");
    size_t checks = 0;
    for (const json::Value c : v["statusCheckRollup"]) {
        const std::string name = c["name"].exists() ? std::string(c["name"].str()) : std::string(c["context"].str());
        const std::string wf(c["workflowName"].str());
        // (a check run's page: .../actions/runs/RUN/job/JOB: its run opens in a CI run's tab)
        PrTab::Row row;
        const std::string url(c["detailsUrl"].exists() ? c["detailsUrl"].str() : c["targetUrl"].str());
        if (const size_t at = url.find("/actions/runs/"); at != std::string::npos) row.kind = PrTab::Row::kCheck, row.run = std::atoll(url.c_str() + at + 14);
        put(pr_mark(c["status"].str(), c["conclusion"].str(), c["state"].str()) + " " + (wf.empty() ? "" : wf + " / ") + name, row);
        ++checks;
    }
    if (!checks) put("(none)");
    put("");
    put("## Files");
    put("");
    for (const json::Value f : v["files"]) {
        PrTab::Row row;
        row.kind = PrTab::Row::kFile;
        row.path = std::string(f["path"].str());
        put(row.path + "  +" + std::to_string(f["additions"].integer()) + " \xE2\x88\x92" + std::to_string(f["deletions"].integer()), row);
    }
    put("");
    put("## Conversation");
    for (const json::Value c : v["comments"]) {
        put("");
        put("### " + std::string(c["author"]["login"].str()) + " \xC2\xB7 " + std::string(c["createdAt"].str()).substr(0, 10));
        put("");
        put_block(docs_markdown(c["body"].str()));
    }
    if (v["comments"].size() == 0) put(""), put("(none)");
    put("");
    put("## Review threads");
    const PrUi& u = *pr_;
    bool any = false;
    for (size_t i = 0; i < u.comments.size(); ++i) {
        const PrComment& c = u.comments[i];
        if (c.reply_to) continue;
        any = true;
        put("");
        PrTab::Row row;
        row.kind = PrTab::Row::kComment;
        row.comment = i;
        put("### " + c.path + (c.taken_out ? " (taken out)" : c.line ? ":" + std::to_string(c.line) : " (changed since)"), row);
        auto one = [&](const PrComment& x, size_t at) {
            PrTab::Row r;
            r.kind = PrTab::Row::kComment;
            r.comment = at;
            const std::string lead = x.reply_to ? "  " : "";
            std::string b = x.body;
            std::replace(b.begin(), b.end(), '\n', ' ');
            put(lead + x.author + ": " + b, r);
        };
        one(c, i);
        for (size_t j = 0; j < u.comments.size(); ++j)
            if (u.comments[j].reply_to == c.id) one(u.comments[j], j);
    }
    if (!any) put(""), put("(none)");
    if (!u.pending.empty() && u.pending_number == n) {
        put("");
        put("## Pending review");
        put("");
        for (const PrUi::Pending& p : u.pending) {
            PrTab::Row row;
            row.kind = PrTab::Row::kFile;
            row.path = p.path;
            put(p.path + ":" + std::to_string(p.line) + "  " + p.body, row);
        }
    }
    while (text.ends_with('\n')) text.pop_back();
    u64& id = tabs_[n];
    Doc* d = panels_.view_open(&id, ("PR #" + std::to_string(n)).c_str());
    d->prtab = tab;
    d->measurer = {};
    d->ed.open_bytes({}, text);
    d->ed.mark_saved();
    d->wrap_choice = 1;
    code_.set_language(*d, "markdown");
    // (the base and the pull request's head fetched, for its files' diffs: refs/blit/pr/N)
    const std::string root = workspace_.git_root();
    if (!root.empty() && is_remote(root))  // (there: by blit's git, which runs where the repository is)
        repo_.git_text(0, {"fetch", "--quiet", "origin", tab->base, "+pull/" + std::to_string(n) + "/head:refs/blit/pr/" + std::to_string(n)}, {});
    else if (!root.empty())
        scripts_.script_run({"git", "fetch", "--quiet", "origin", tab->base, "+pull/" + std::to_string(n) + "/head:refs/blit/pr/" + std::to_string(n)}, root, [](int, const std::string&, const std::string&) {});
    status_.redraw();
}

// Enter in a pull request's tab: a check's CI run, a file's diff, a comment's line.
bool PrFeature::tab_key(const SDL_KeyboardEvent& k) {
    Doc* d = docs_.front_doc();
    if (!d || !d->prtab || (k.key != SDLK_RETURN && k.key != SDLK_KP_ENTER) || (k.mod & (SDL_KMOD_CTRL | SDL_KMOD_ALT | SDL_KMOD_GUI | SDL_KMOD_SHIFT))) return false;
    const PrTab t = *d->prtab;
    const u64 line = d->ed.buf.line_of(d->ed.cursor());
    panels_.key_taken();
    if (line >= t.rows.size()) return true;
    const PrTab::Row& r = t.rows[line];
    switch (r.kind) {
        case PrTab::Row::kCheck: forge_.ci_show_run(r.run, "run " + std::to_string(r.run)); break;
        case PrTab::Row::kFile: {
            const std::string pr = "refs/blit/pr/" + std::to_string(t.number);
            repo_.git_open_view({"diff", "--no-ext-diff", "--src-prefix=a/", "--dst-prefix=b/", "origin/" + t.base + "..." + pr, "--", r.path}, std::string(gitui::name_of(r.path)) + " (#" + std::to_string(t.number) + ")", gitui::kViewOther, r.path);
            break;
        }
        case PrTab::Row::kComment:
            if (pr_ && pr_->number == t.number) comment_menu(r.comment);
            break;
        default: break;
    }
    return true;
}

// The pull request whose tab is in front (else the last one opened): 0 if none.
i64 PrFeature::here() {
    if (docs_.front_doc() && docs_.front_doc()->prtab) return docs_.front_doc()->prtab->number;
    return pr_ ? pr_->number : 0;
}

// What is told to it from its tab: a comment, a review, a merge (asked first).
void PrFeature::tell(const std::string& what) {
    const i64 n = here();
    if (!n) return status_.notify("No pull request open in a tab", 1);
    const std::string tag = "#" + std::to_string(n);
    auto again = [this, n](int code, const std::string& out, const std::string& err) {
        if (code != 0) return status_.notify(gh_failed(code, out, err), code < 0 ? 1 : 0);
        tab(n);
    };
    if (what == "comment") {
        status_.ask("Comment on " + tag, {}, [this, n, tag, again](const std::string& text) {
            if (text.empty() || !status_.confirm("Post this comment on " + tag + " on GitHub?\n\n" + text, "Post")) return;
            run({"pr", "comment", std::to_string(n), "--body", text}, again);
        });
    } else if (what == "merge") {
        status_.choose("Merge " + tag, {"Merge commit", "Squash and merge", "Rebase and merge"}, [this, n, tag, again](int k) {
            if (k < 0 || k > 2) return;
            static const char* const kHow[] = {"--merge", "--squash", "--rebase"};
            if (!status_.confirm("Merge " + tag + " on GitHub (" + std::string(k == 0 ? "a merge commit" : k == 1 ? "squashed" : "rebased") + ")?", "Merge")) return;
            run({"pr", "merge", std::to_string(n), kHow[k]}, again);
        });
    } else if (what == "approve" || what == "request-changes") {
        review(n, what);
    }
}

// A comment on the line the cursor is on, kept for the pull request's pending review.
void PrFeature::pending_add() {
    const i64 n = here();
    if (!n) return status_.notify("No pull request open in a tab", 1);
    Doc& d = *docs_.front_doc();
    const std::string root = workspace_.git_root();
    const std::string full = full_path(d.ed.path);
    const std::string rel = root.empty() || d.ed.path.empty() || !full.starts_with(root + "/") ? std::string() : full.substr(root.size() + 1);
    if (rel.empty()) return status_.notify("Not a file of the repository", 1);
    const i64 line = static_cast<i64>(d.ed.buf.line_of(d.ed.cursor())) + 1;
    status_.ask("Comment on " + rel + ":" + std::to_string(line), {}, [this, n, rel, line](const std::string& text) {
        if (text.empty()) return;
        PrUi& u = *pr_;
        if (u.pending_number != n) u.pending.clear(), u.pending_number = n;
        u.pending.push_back({rel, line, text});
        status_.notify(std::to_string(u.pending.size()) + (u.pending.size() == 1 ? " comment" : " comments") + " in the pending review of #" + std::to_string(n));
        if (tabs_.contains(n)) tab(n);
    });
}

// The pending review sent, as one review: its line comments, with a verdict and a word.
void PrFeature::pending_submit() {
    if (!pr_ || pr_->pending.empty()) return status_.notify("No pending review", 1);
    const i64 n = pr_->pending_number;
    const std::string tag = "#" + std::to_string(n);
    status_.choose("Send the review of " + tag, {"Comment", "Approve", "Ask for changes"}, [this, n, tag](int k) {
        if (k < 0 || k > 2) return;
        static const char* const kEvent[] = {"COMMENT", "APPROVE", "REQUEST_CHANGES"};
        status_.ask("The review's own words", {}, [this, n, tag, k](const std::string& body) {
            const PrUi& u = *pr_;
            if (!status_.confirm("Send a review of " + tag + " with " + std::to_string(u.pending.size()) + (u.pending.size() == 1 ? " line comment" : " line comments") + " on GitHub?", "Send")) return;
            std::vector<std::string> args = {"api", "-X", "POST", "repos/{owner}/{repo}/pulls/" + std::to_string(n) + "/reviews", "-f", std::string("event=") + kEvent[k]};
            if (!body.empty()) args.insert(args.end(), {"-f", "body=" + body});
            for (const PrUi::Pending& p : u.pending)
                args.insert(args.end(), {"-f", "comments[][path]=" + p.path, "-F", "comments[][line]=" + std::to_string(p.line), "-f", "comments[][body]=" + p.body});
            run(std::move(args), [this, n](int code, const std::string& out, const std::string& err) {
                if (code != 0) return status_.notify(gh_failed(code, out, err), code < 0 ? 1 : 0);
                pr_->pending.clear();
                status_.notify("Review sent");
                tab(n);
            });
        });
    });
}

// A pull request made of the branch checked out: its title (the last
// commit's, to change) and its description asked for, then made (asked first).
void PrFeature::create() {
    const std::string root = workspace_.git_root();
    if (root.empty()) return status_.notify("Not in a git repository");
    scripts_.script_run({"git", "log", "-1", "--format=%s"}, root, [this](int, const std::string& subject, const std::string&) {
        std::string first = subject.substr(0, subject.find('\n'));
        status_.ask("Title", first, [this](const std::string& title) {
            if (title.empty()) return;
            status_.ask("Description", {}, [this, title](const std::string& body) {
                if (!status_.confirm("Make a pull request on GitHub of this branch: \xE2\x80\x9C" + title + "\xE2\x80\x9D?", "Make it")) return;
                run({"pr", "create", "--title", title, "--body", body}, [this](int code, const std::string& out, const std::string& err) {
                    if (code != 0) return status_.notify(gh_failed(code, out, err), code < 0 ? 1 : 0);
                    const std::string url = first_line(out);
                    const size_t slash = url.rfind('/');
                    const i64 made = slash == std::string::npos ? 0 : std::atoll(url.c_str() + slash + 1);
                    status_.notify("Made " + (made ? "#" + std::to_string(made) : url));
                    if (made) tab(made);
                });
            });
        });
    });
}

}  // namespace blit

namespace blit {

// The Git tab's word on the branch checked out: its pull request and its
// checks ("#12 ✓3 ✗1 ●1"), asked of gh in the background, again a minute
// after it was last asked or when the branch changes; only for a
// repository with a remote on GitHub.
std::string PrFeature::branch_state(const std::string& root, const std::string& branch) {
    PrBranch& b = branch_;
    const std::string key = root + "\n" + branch;
    const u64 now = SDL_GetTicksNS();
    if (key != b.key) b.key = key, b.state.clear(), b.at_ns = 0;
    if (b.asking || (b.at_ns && now - b.at_ns < 60'000'000'000ull)) return b.state;
    if (github_repo(repo_.git_origin()).empty()) {
        std::string config;
        if (is_remote(root) || !fs_read(root + "/.git/config", &config) || config.find("github.com") == std::string::npos) {
            b.at_ns = now;  // (not GitHub's: not asked)
            return b.state;
        }
    }
    b.asking = true;
    b.at_ns = now;
    std::vector<std::string> args = {"pr", "view", "--json", "number,statusCheckRollup"};
    std::string cwd = root;
    if (is_remote(root)) args.insert(args.begin() + 2, branch);  // (gh cannot tell the branch checked out there: named)
    if (!gh_there(args, &cwd)) return b.state;
    args.insert(args.begin(), gh_program());
    scripts_.script_run(std::move(args), cwd, [this, key](int code, const std::string& out, const std::string&) {
        PrBranch& p = branch_;
        p.asking = false;
        if (p.key != key) return;
        p.state.clear();
        json::Doc doc;
        if (code != 0 || !doc.parse(out)) return;
        const json::Value v = doc.root();
        int pass = 0, fail = 0, wait = 0;
        for (const json::Value c : v["statusCheckRollup"]) {
            const std::string m = pr_mark(c["status"].str(), c["conclusion"].str(), c["state"].str());
            (m == "\xE2\x9C\x93" ? pass : m == "\xE2\x9C\x97" ? fail : wait) += 1;
        }
        p.state = "#" + std::to_string(v["number"].integer());
        if (pass) p.state += " \xE2\x9C\x93" + std::to_string(pass);
        if (fail) p.state += " \xE2\x9C\x97" + std::to_string(fail);
        if (wait) p.state += " \xE2\x97\x8F" + std::to_string(wait);
        status_.redraw();
    });
    return b.state;
}

}  // namespace blit
